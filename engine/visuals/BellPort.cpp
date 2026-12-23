// SPDX-License-Identifier: GPL-2.0-or-later
#include "BellPort.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <utility>

#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/serial/IOSerialKeys.h>
#include <libproc.h>
#elif defined(__linux__)
#include <filesystem>
#include <fstream>
#endif

namespace tubarig
{

namespace
{
/** PJRC's: the Teensy's USB types that have a serial port all lie in this range. */
bool isTeensy (long vendor, long product) noexcept { return vendor == 0x16C0 && product >= 0x0476 && product <= 0x04DF; }

constexpr double retrySeconds = 1.0;
constexpr double questionSeconds = 1.0, laterQuestionSeconds = 10.0;
constexpr int maxQuestions = 5;         // without an answer: old firmware
constexpr double stalledSeconds = 2.0;  // the port takes nothing for this long: open it again

#if defined(__APPLE__)
long numberOf (io_object_t service, CFStringRef key)
{
    long value = -1;
    if (auto ref = IORegistryEntrySearchCFProperty (service, kIOServicePlane, key, kCFAllocatorDefault, kIORegistryIterateRecursively | kIORegistryIterateParents))
    {
        if (CFGetTypeID (ref) == CFNumberGetTypeID())
            CFNumberGetValue (static_cast<CFNumberRef> (ref), kCFNumberLongType, &value);
        CFRelease (ref);
    }
    return value;
}

std::string textOf (io_object_t service, CFStringRef key, bool ofParents)
{
    char text[1024] {};
    const auto ref = ofParents ? IORegistryEntrySearchCFProperty (service, kIOServicePlane, key, kCFAllocatorDefault, kIORegistryIterateRecursively | kIORegistryIterateParents)
                               : IORegistryEntryCreateCFProperty (service, key, kCFAllocatorDefault, 0);
    if (ref != nullptr)
    {
        if (CFGetTypeID (ref) == CFStringGetTypeID())
            CFStringGetCString (static_cast<CFStringRef> (ref), text, sizeof (text), kCFStringEncodingUTF8);
        CFRelease (ref);
    }
    return text;
}

/** Another program that has the port open ("" = none seen). */
std::string userOf (const std::string& path)
{
    pid_t pids[64] {};
    const int bytes = proc_listpidspath (PROC_ALL_PIDS, 0, path.c_str(), 0, pids, sizeof (pids));
    for (int i = 0; i < bytes / static_cast<int> (sizeof (pid_t)); ++i)
        if (pids[i] > 0 && pids[i] != getpid())
        {
            char name[256] {};
            return proc_name (pids[i], name, sizeof (name)) > 0 ? name : "another program";
        }
    return {};
}
#elif defined(__linux__)
std::string readLine (const std::filesystem::path& file)
{
    std::ifstream in (file);
    std::string line;
    std::getline (in, line);
    return line;
}

std::string userOf (const std::string& path)
{
    std::error_code e;
    for (std::filesystem::directory_iterator it ("/proc", e), end; ! e && it != end; it.increment (e))
    {
        const auto pid = it->path().filename().string();
        if (pid.find_first_not_of ("0123456789") != std::string::npos || pid == std::to_string (getpid()))
            continue;
        std::error_code f;  // another user's: can't be read
        for (std::filesystem::directory_iterator fd (it->path() / "fd", f), last; ! f && fd != last; fd.increment (f))
        {
            std::error_code g;
            if (std::filesystem::read_symlink (fd->path(), g) == path)
                return readLine (it->path() / "comm");
        }
    }
    return {};
}
#else
std::string userOf (const std::string&) { return {}; }
#endif
} // namespace

std::vector<BellPort::Device> BellPort::findTeensys()
{
    std::vector<Device> found;
#if defined(__APPLE__)
    io_iterator_t all = 0;
    if (IOServiceGetMatchingServices (kIOMainPortDefault, IOServiceMatching (kIOSerialBSDServiceValue), &all) != KERN_SUCCESS)
        return found;
    while (const auto service = IOIteratorNext (all))
    {
        if (isTeensy (numberOf (service, CFSTR ("idVendor")), numberOf (service, CFSTR ("idProduct"))))
            if (auto path = textOf (service, CFSTR (kIOCalloutDeviceKey), false); ! path.empty())
                found.push_back ({ std::move (path), textOf (service, CFSTR ("USB Serial Number"), true) });
        IOObjectRelease (service);
    }
    IOObjectRelease (all);
#elif defined(__linux__)
    std::error_code e;
    for (std::filesystem::directory_iterator it ("/sys/class/tty", e), end; ! e && it != end; it.increment (e))
    {
        const auto name = it->path().filename().string();
        if (name.rfind ("ttyACM", 0) != 0)
            continue;
        // device is the USB interface; its parent is the Teensy
        std::error_code f;
        const auto usb = std::filesystem::canonical (it->path() / "device", f).parent_path();
        if (! f && isTeensy (std::strtol (readLine (usb / "idVendor").c_str(), nullptr, 16), std::strtol (readLine (usb / "idProduct").c_str(), nullptr, 16)))
            found.push_back ({ "/dev/" + name, readLine (usb / "serial") });
    }
#endif
    std::sort (found.begin(), found.end(), [] (const Device& a, const Device& b) { return a.path < b.path; });
    return found;
}

BellPort::BellPort (Finder finder)
    : find (std::move (finder))
{
}

BellPort::~BellPort() { release(); }

BellPort::Status BellPort::getStatus() const
{
    const std::lock_guard<std::mutex> guard (lock);
    return status;
}

void BellPort::say (State state, std::string text)
{
    const std::lock_guard<std::mutex> guard (lock);
    status.state = state;
    status.text = std::move (text);
    status.sent = sent;
    status.skipped = skipped;
}

void BellPort::close (bool dropRest)
{
    if (fd < 0)
        return;
    if (dropRest)
        tcflush (fd, TCOFLUSH);  // or close() waits for what a stalled port won't take
    ioctl (fd, TIOCNXCL);  // Linux keeps it on the terminal as long as anyone else has that open
    ::close (fd);
    fd = -1;
    length = written = 0;
}

void BellPort::lost (const std::string& why, double now)
{
    close();
    nextTry = now + retrySeconds;
    say (State::searching, why);
}

void BellPort::connect (const std::string& serial, double now)
{
    nextTry = now + retrySeconds;
    wanted = serial;
    const auto devices = find();
    const auto device = std::find_if (devices.begin(), devices.end(), [&serial] (const Device& d) { return serial.empty() || d.serial == serial; });
    if (device == devices.end())
        return say (State::searching, devices.empty() ? "LED bell not found: is its USB cable plugged in?" : "LED bell not found: no Teensy with USB serial number " + serial);

    if (const auto user = userOf (device->path); ! user.empty())
        return say (State::busy, "LED bell: " + user + " is using it. Close its serial port first");
    fd = ::open (device->path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
    {
        const int e = errno;
        return e == EBUSY ? say (State::busy, "LED bell: another program is using it")
                          : say (State::failed, "LED bell: can't open " + device->path + ": " + std::strerror (e)
                                                    + (e == EACCES ? " (on Linux the user must be in the dialout group)" : ""));
    }
    ioctl (fd, TIOCEXCL);  // nobody else opens it while we have it
    termios t {};
    if (tcgetattr (fd, &t) == 0)
    {
        cfmakeraw (&t);
        t.c_cflag |= CLOCAL | CREAD;
#ifdef CRTSCTS
        t.c_cflag &= ~static_cast<tcflag_t> (CRTSCTS);
#endif
        cfsetspeed (&t, B115200);  // USB ignores it
        tcsetattr (fd, TCSANOW, &t);
    }
    length = written = 0;
    lastMoved = now;
    path = device->path;
    answer.clear();
    count = oldBellBytes;
    questions = 0;
    nextQuestion = now;
    frameMicros = 0;
    sayConnected();
}

void BellPort::sayConnected()
{
    auto text = "LED bell connected (" + path + ")";  // it has to fit under the preview
    if (count > oldBellBytes && frameMicros > 0)
    {
        char time[48] {};
        std::snprintf (time, sizeof (time), "LED bell connected, %.1f ms a frame", static_cast<double> (frameMicros) * 0.001);
        text = time;
    }
    else if (count == oldBellBytes && questions >= maxQuestions)
    {
        text = "LED bell connected, but its firmware is old";
    }
    say (State::connected, std::move (text));
}

void BellPort::talk (double now)
{
    char in[64];
    for (ssize_t n = 0; (n = ::read (fd, in, sizeof (in))) > 0;)
        answer.append (in, static_cast<std::size_t> (n));
    for (auto end = answer.find ('\n'); end != std::string::npos; end = answer.find ('\n'))
    {
        unsigned takes = 0;
        long micros = 0;
        if (std::sscanf (answer.c_str(), "SousaVFX %u %ld", &takes, &micros) == 2)
        {
            count = takes >= std::tuple_size_v<BellBytes> ? std::tuple_size_v<BellBytes> : oldBellBytes;
            frameMicros = micros;
            sayConnected();
        }
        answer.erase (0, end + 1);
    }
    if (answer.size() > 256)
        answer.clear();  // not ours

    const bool answered = count > oldBellBytes;
    if (now < nextQuestion || written != length || (! answered && questions >= maxQuestions))
        return;
    nextQuestion = now + (answered ? laterQuestionSeconds : questionSeconds);
    frame = {};
    frame[0] = 2;  // COBS of one byte
    frame[1] = '?';
    length = 3;
    written = 0;
    push();
    if (written == 0)
        length = 0;
    if (++questions == maxQuestions && ! answered)
        sayConnected();
}

bool BellPort::push()
{
    while (written < length)
    {
        const auto n = ::write (fd, frame.data() + written, length - written);
        if (n > 0)
            written += static_cast<std::size_t> (n);
        else
            return n == 0 || errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
    }
    return true;
}

void BellPort::send (const BellBytes& bytes, const std::string& serial, double now)
{
    if (fd >= 0 && serial != wanted)
    {
        release();
        nextTry = 0.0;
    }
    if (fd < 0)
    {
        if (now < nextTry)
            return;
        connect (serial, now);
        if (fd < 0)
            return;
    }

    // The rest of a frame that left in part goes first: half a frame would spoil the next one too
    bool there = push();
    talk (now);
    if (there && written == length)
    {
        length = frameBell (bytes, frame, count);
        written = 0;
        there = push();
        if (written > 0)
        {
            ++sent;
            lastMoved = now;
        }
        else
        {
            length = 0;  // the port is full: this frame is skipped
            ++skipped;
        }
    }
    else
    {
        ++skipped;
    }
    if (! there)
        return lost ("LED bell unplugged; waiting for it", now);
    if (now - lastMoved > stalledSeconds)
        return lost ("LED bell doesn't answer; trying again", now);

    const std::lock_guard<std::mutex> guard (lock);
    status.sent = sent;
    status.skipped = skipped;
}

void BellPort::release()
{
    if (fd >= 0)
    {
        bool sentAll = false;
        const auto wait = [] (const auto& done)
        {
            for (int i = 0; i < 50 && ! done(); ++i)
                std::this_thread::sleep_for (std::chrono::milliseconds (2));
        };
        const auto finish = [this]
        {
            return ! push() || written == length;
        };
        wait (finish);  // the frame under way
        if (written == length)
        {
            length = frameBell (blackBell(), frame, count);
            written = 0;
            wait (finish);
            wait ([this, &sentAll]
                  {
                      int left = 0;
                      return sentAll = written == length && (ioctl (fd, TIOCOUTQ, &left) != 0 || left == 0);
                  });
        }
        close (! sentAll);  // Linux may still be passing on what it counts as sent
    }
    nextTry = 0.0;
    say (State::off, {});
}

} // namespace tubarig
