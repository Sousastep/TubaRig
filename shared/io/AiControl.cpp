// SPDX-License-Identifier: GPL-2.0-or-later
#include "shared/io/AiControl.h"

#include "engine/control/Studio.h"

#include <yup_events/yup_events.h>

#include <atomic>
#include <fcntl.h>
#include <string>
#include <unistd.h>

namespace tubarig
{

namespace
{
/** Written owner-only from the start (the token in it lets a program drive the rig). */
bool writePrivateFile (const yup::File& file, const yup::String& text)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    const int fd = ::open (file.getFullPathName().toRawUTF8(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return false;
    const std::string bytes = text.toStdString();
    const bool ok = ::write (fd, bytes.data(), bytes.size()) == static_cast<ssize_t> (bytes.size());
    ::close (fd);
    return ok;
}
} // namespace

struct AiControl::Shared
{
    control::Context* context = nullptr;  // message thread only
    control::Studio* studio = nullptr;    // its waitForJob: any thread
    control::Controller controller;       // message thread only
    std::atomic<bool> closing { false };
};

AiControl::AiControl (control::Context& context)
    : shared (std::make_shared<Shared>())
    , server ([this] (const yup::String& tool, const yup::var& args) { return dispatch (tool, args); })
{
    shared->context = &context;
    shared->studio = context.studio();
}

AiControl::~AiControl()
{
    shared->closing = true;  // a request waiting on the message thread gives up at once
    shared->context = nullptr;
    shared->studio = nullptr;
    setEnabled (false);
}

bool AiControl::setEnabled (bool on)
{
    const auto file = control::endpointFile (control::appDataDirectory());
    error.clear();
    if (! on)
    {
        if (! server.isRunning())
            return true;  // never touch a control.json another TubaRig (a benchmark run) wrote
        // A request waiting for this (message) thread would hold stop() up: let it give up
        const bool wasClosing = shared->closing.exchange (true);
        server.stop();
        shared->closing = wasClosing;
        shared->controller.reset();  // an open batch stays as separate undo steps
        file.deleteFile();
        return true;
    }
    if (server.isRunning())
        return true;
    if (! server.start())
    {
        error = "couldn't open a local socket";
        return false;
    }
    if (! writePrivateFile (file, control::toJson (server.getEndpoint())))
    {
        server.stop();
        error = "couldn't write " + file.getFullPathName();
        return false;
    }
    return true;
}

control::Reply AiControl::dispatch (const yup::String& tool, const yup::var& args)
{
    // A render job (12e): wait for it here, on the server thread, never on the message thread
    constexpr int jobWaitMs = 10000;
    if (tool == "get_job")
        if (auto* studio = shared->studio)
            studio->waitForJob (static_cast<int> (args.getProperty ("job", 0)), jobWaitMs);

    auto reply = runOnMessageThread (tool, args);

    if (reply.ok && tool != "get_job" && static_cast<bool> (reply.result.getProperty ("pending", false)) && reply.result.hasProperty ("job"))
        if (auto* studio = shared->studio)
        {
            const int job = static_cast<int> (reply.result.getProperty ("job", 0));
            studio->waitForJob (job, jobWaitMs);
            auto args2 = control::object();
            control::set (args2, "job", job);
            reply = runOnMessageThread ("get_job", args2);
        }
    return reply;
}

control::Reply AiControl::runOnMessageThread (const yup::String& tool, const yup::var& args)
{
    // Server thread: the models live on the message thread, so the tool runs there
    struct Pending
    {
        yup::WaitableEvent done;
        control::Reply reply = control::Reply::failure ("TubaRig is closing");
    };
    // Pace live edits so each one can be seen landing on the canvas (this thread waits, not the
    // UI); a candidate's edits aren't shown, so they aren't paced
    const auto target = args.getProperty ("target", "live").toString();
    if (const auto* t = control::findTool (tool); t != nullptr && ! t->readOnly && (target.isEmpty() || target == "live")
                                                  && ! control::Studio::handles (tool))
    {
        const auto wait = lastEdit + editPaceMs - yup::Time::getMillisecondCounterHiRes();
        if (wait > 0.0)
            yup::Thread::sleep (static_cast<int> (wait));
        lastEdit = yup::Time::getMillisecondCounterHiRes();
    }

    auto pending = std::make_shared<Pending>();
    auto state = shared;
    yup::MessageManager::callAsync ([pending, state, tool, args]
    {
        if (state->context != nullptr && ! state->closing)
            pending->reply = state->controller.handle (tool, args, *state->context);
        pending->done.signal();
    });
    for (int waited = 0; waited < 15000; waited += 50)
    {
        if (pending->done.wait (50))
            return pending->reply;
        if (state->closing)
            break;
    }
    return control::Reply::failure (state->closing ? "TubaRig is closing" : "TubaRig is busy: try again");
}

} // namespace tubarig
