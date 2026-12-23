// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/visuals/BellState.h"

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace tubarig
{

/** The USB cable to the bell's Teensy (PLAN_VFX §6): plain POSIX calls, macOS and Linux. One thread
    calls everything but getStatus(). Nothing here waits for the bell: a full port skips the frame,
    an unplugged one is looked for once a second. */
class BellPort
{
public:
    struct Device
    {
        std::string path;    // /dev/cu.usbmodem..., /dev/ttyACM0
        std::string serial;  // its USB serial number
    };
    using Finder = std::function<std::vector<Device>()>;

    /** The Teensys plugged in, told by their USB identity, never by the port's name. */
    static std::vector<Device> findTeensys();

    explicit BellPort (Finder finder = findTeensys);
    ~BellPort();  // as release()
    BellPort (const BellPort&) = delete;
    BellPort& operator= (const BellPort&) = delete;

    /** Sends a frame. serial: which Teensy ("" = the first). now: seconds, any steady clock. */
    void send (const BellBytes& bytes, const std::string& serial, double now);
    /** Makes the bell dark (it keeps its last picture otherwise) and frees the port. Takes up to 0.2 s if
        the bell doesn't read. */
    void release();

    enum class State { off, searching, connected, busy, failed };
    struct Status
    {
        State state = State::off;
        std::string text;            // for the user: what is connected, or what is wrong
        std::uint64_t sent = 0, skipped = 0;
    };
    Status getStatus() const;  // any thread

private:
    void connect (const std::string& serial, double now);
    void lost (const std::string& why, double now);
    /** Asks which bytes the firmware takes, and reads its answer; old firmware never gives one. */
    void talk (double now);
    void sayConnected();
    bool push();  // writes what is left of `frame`, as far as the port takes it; false: the port is gone
    void close (bool dropRest = true);  // dropRest: what the port hasn't sent yet is thrown away
    void say (State state, std::string text);

    Finder find;
    int fd = -1;
    std::string wanted;           // the serial number connect() looked for
    std::array<std::uint8_t, maxBellFrame> frame {};
    std::size_t length = 0, written = 0;  // a frame the port took only a part of
    double nextTry = 0.0, lastMoved = 0.0;
    std::string path, answer;             // the open port; what was read of an answer
    std::size_t count = oldBellBytes;     // how many bytes the firmware takes
    double nextQuestion = 0.0;
    int questions = 0;
    long frameMicros = 0;                 // the longest the firmware took for a frame lately
    std::uint64_t sent = 0, skipped = 0;

    mutable std::mutex lock;  // status
    Status status;
};

} // namespace tubarig
