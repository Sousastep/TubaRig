// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/control/ControlHandler.h"
#include "engine/control/ControlSocket.h"

#include <memory>

namespace tubarig
{

/** AI control (PLAN_AI_CONTROL.md): while on, listens on 127.0.0.1 for tubarig-mcp and writes
    control.json (port and token, mode 0600) to Application Support; off removes it. Each request
    runs on the message thread against `context`. Off at every launch. Main thread. */
class AiControl
{
public:
    explicit AiControl (const control::Context& context);
    ~AiControl();

    /** False if it couldn't start (getError() says why); then it stays off. */
    bool setEnabled (bool on);
    bool isEnabled() const noexcept { return server.isRunning(); }
    const yup::String& getError() const noexcept { return error; }
    int getRequestCount() const noexcept { return server.getRequestCount(); }

private:
    control::Reply dispatch (const yup::String& tool, const yup::var& args);

    struct Shared;
    std::shared_ptr<Shared> shared;
    control::Server server;
    yup::String error;
};

} // namespace tubarig
