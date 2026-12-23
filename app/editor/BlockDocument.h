// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/visuals/VisualBlocks.h"
#include "shared/RigSession.h"

#include <map>
#include <string>
#include <vector>

namespace tubarig
{

/** What a canvas of binding blocks shows and edits: the Bindings, or the Visuals (PLAN_VFX 14c).
    BindingEditor and its settings panel work on either through this. Main thread. */
class BlockDocument
{
public:
    virtual ~BlockDocument() = default;

    virtual bool isVisuals() const = 0;
    virtual const BindingModel& get() const = 0;
    virtual BindingModel& getForEdit() = 0;
    /** After an edit: saves, and (if recompile) it runs. */
    virtual void commit (bool recompile = true) = 0;
    virtual int getRevision() const = 0;

    /** Why it doesn't run ("" = it does), and the blocks that refer to something that isn't there. */
    virtual std::string getError() const = 0;
    virtual std::vector<std::string> getUnresolved() const = 0;
    /** The number boxes' live values, and how often each went on. */
    virtual std::map<std::string, std::vector<Signal>> getValues() const = 0;
    virtual std::map<std::string, std::vector<std::uint32_t>> getEdges() const = 0;

    /** A block's button. */
    virtual void press (const std::string&) {}

    /** The palette. */
    virtual const std::vector<BindingRegistry::Entry>& getTypes() const = 0;
};

class BindingsDocument final : public BlockDocument
{
public:
    BindingsDocument (RigSession& s, Engine& e) : session (s), engine (e) {}

    bool isVisuals() const override { return false; }
    const BindingModel& get() const override { return session.getBindings(); }
    BindingModel& getForEdit() override { return session.getBindingsForEdit(); }
    void commit (bool recompile) override { session.commitBindings (recompile); }
    int getRevision() const override { return session.getBindingRevision(); }
    std::string getError() const override { return engine.getBindingError(); }
    std::vector<std::string> getUnresolved() const override { return engine.getUnresolvedTargets(); }
    std::map<std::string, std::vector<Signal>> getValues() const override { return engine.getBindingValues(); }
    std::map<std::string, std::vector<std::uint32_t>> getEdges() const override { return engine.getBindingEdges(); }
    const std::vector<BindingRegistry::Entry>& getTypes() const override { return BindingRegistry::entries(); }

private:
    RigSession& session;
    Engine& engine;
};

class VisualsDocument final : public BlockDocument
{
public:
    explicit VisualsDocument (RigSession& s) : session (s) {}

    bool isVisuals() const override { return true; }
    const BindingModel& get() const override { return session.getVisuals(); }
    BindingModel& getForEdit() override { return session.getVisualsForEdit(); }
    void commit (bool recompile) override { session.commitVisuals (recompile); }
    void press (const std::string& id) override { session.pressVisual (id); }
    int getRevision() const override { return session.getVisualsRevision(); }
    std::string getError() const override { return session.getVisualsError(); }
    std::vector<std::string> getUnresolved() const override { return session.getUnresolvedVisuals(); }
    std::map<std::string, std::vector<Signal>> getValues() const override { return session.getVisualValues(); }
    std::map<std::string, std::vector<std::uint32_t>> getEdges() const override { return session.getVisualEdges(); }
    const std::vector<BindingRegistry::Entry>& getTypes() const override { return VisualRegistry::entries(); }

private:
    RigSession& session;
};

} // namespace tubarig
