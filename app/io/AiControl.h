// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/control/ControlHandler.h"
#include "engine/control/ControlSocket.h"

#include <memory>

namespace tubarig
{

/** AI control (PLAN_AI_CONTROL.md): while on, listens on 127.0.0.1 for tubarig-mcp and writes
    control.json (port and token, mode 0600) to Application Support; off removes it. Each request
    runs on the message thread against `context` through one control::Controller (which keeps an
    open batch between calls); edits are paced editPaceMs apart. Off at every launch. Main thread. */
class AiControl
{
public:
    explicit AiControl (control::Context& context);

    /** The least time between two edits, so the user can follow them on the canvas. */
    static constexpr int editPaceMs = 150;
    ~AiControl();

    /** False if it couldn't start (getError() says why); then it stays off. */
    bool setEnabled (bool on);
    bool isEnabled() const noexcept { return server.isRunning(); }
    const yup::String& getError() const noexcept { return error; }
    int getRequestCount() const noexcept { return server.getRequestCount(); }
    /** The AI clients connected now (tubarig-mcp processes heard from in the last few
        seconds), by name. Empty while off. */
    std::vector<yup::String> getClients() const { return server.getClients(); }

private:
    control::Reply dispatch (const yup::String& tool, const yup::var& args);
    control::Reply runOnMessageThread (const yup::String& tool, const yup::var& args);

    struct Shared;
    double lastEdit = 0.0;  // server thread
    std::shared_ptr<Shared> shared;
    control::Server server;
    yup::String error;
};

} // namespace tubarig
