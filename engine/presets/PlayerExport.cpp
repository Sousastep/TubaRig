// SPDX-License-Identifier: GPL-2.0-or-later
#include "PlayerExport.h"

#include "engine/core/PluginHost.h"
#include "engine/dsp/SampleFile.h"
#include "engine/graph/FocusKeys.h"
#include "engine/graph/RigEdits.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <utility>

namespace tubarig::playerexport
{

namespace
{
constexpr const char* performanceFile = "performance.tubaperf.json";
constexpr const char* infoFile = "export.json";
constexpr const char* rigExtension = ".tubarig.json";

/** Copies the samples of one export, each once, under names that don't clash. */
class SampleCopier
{
public:
    SampleCopier (const yup::File& folder, Report& r)
        : samplesFolder (folder.getChildFile ("samples"))
        , report (r)
    {
    }

    /** Copies what the rig loads and points it there. prefix: from the file the rig is saved in to the export's folder. */
    yup::Result collect (RigModel& rig, const yup::String& prefix)
    {
        std::vector<std::string> ids;
        const auto& tree = rig.getTree();
        for (int i = 0; i < tree.getNumChildren(); ++i)
            if (tree.getChild (i).getType() == tubarig::ids::Node)
                ids.push_back (tree.getChild (i).getProperty (tubarig::ids::id).toString().toStdString());
        for (const auto& id : ids)
        {
            const auto node = rig.findNode (yup::String (id));
            const auto* entry = findCatalogEntry (node.getProperty (tubarig::ids::type).toString().toStdString(),
                                                  node.getProperty (tubarig::ids::variant).toString().toStdString());
            if (entry == nullptr)
                continue;
            for (const auto& slot : entry->files)
            {
                const auto path = edits::filePath (rig, id, slot.id);
                if (path.empty() || samples::isBuiltin (path) || PluginRef::isPlugin (path))
                    continue;  // a plugin can't run there: its block passes the sound through
                yup::String name;
                if (auto r = copy (path, name); r.failed())
                    return r;
                if (name.isNotEmpty())
                    rig.setFile (yup::String (id), slot.id, prefix + "samples/" + name);
                else
                    noteMissing (edits::spokenName (rig, id) + ": " + path);
            }
        }
        return yup::Result::ok();
    }

    void noteMissing (const std::string& what)
    {
        if (std::find (report.missing.begin(), report.missing.end(), what) == report.missing.end())
            report.missing.push_back (what);
    }

private:
    /** name stays empty if there is no such file. */
    yup::Result copy (const std::string& path, yup::String& name)
    {
        if (const auto done = copied.find (path); done != copied.end())
        {
            name = done->second;
            return yup::Result::ok();
        }
        const yup::File source { yup::File::isAbsolutePath (yup::String (path)) ? yup::String (path) : yup::String() };
        const auto inside = samples::listFolder (path);
        if (! source.existsAsFile() && inside.empty())
            return yup::Result::ok();
        // Names that differ only by case would clash on a USB stick
        const auto legal = yup::File::createLegalFileName (source.getFileName());
        const auto dot = inside.empty() ? legal.lastIndexOfChar ('.') : -1;
        const auto stem = dot > 0 ? legal.substring (0, dot) : legal;
        const auto extension = dot > 0 ? legal.substring (dot) : yup::String();
        name = legal;
        for (int i = 2; ! taken.insert (name.toLowerCase().toStdString()).second; ++i)
            name = stem + "-" + yup::String (i) + extension;
        if (auto r = samplesFolder.createDirectory(); r.failed())
            return r;
        const auto target = samplesFolder.getChildFile (name);
        if (! inside.empty())
            if (auto r = target.createDirectory(); r.failed())
                return r;
        for (const auto& file : inside.empty() ? std::vector<std::string> { path } : inside)
        {
            const yup::File from { yup::String (file) };
            if (! from.copyFileTo (inside.empty() ? target : target.getChildFile (from.getFileName())))
                return yup::Result::fail ("could not copy " + from.getFullPathName());
            ++report.samples;
        }
        copied[path] = name;
        return yup::Result::ok();
    }

    yup::File samplesFolder;
    Report& report;
    std::map<std::string, yup::String> copied;
    std::set<std::string> taken;
};

yup::Result writeText (const yup::File& file, const yup::String& text)
{
    return file.replaceWithText (text) ? yup::Result::ok() : yup::Result::fail ("could not write " + file.getFullPathName());
}

yup::Result fill (const Performance& performance, const yup::File& presetDirectory, yup::Time now, Report& report)
{
    SampleCopier copier (report.folder, report);
    RigModel rig;
    if (auto r = RigModel::fromJsonString (performance.rig.toJsonString(), rig); r.failed())
        return r;
    focuskeys::removeAll (rig.getTree());  // no canvas there; a player from before them would refuse the rig
    if (auto r = copier.collect (rig, {}); r.failed())
        return r;

    // The rigs its Graph Actions load
    std::set<yup::String> presetNames;
    const auto& bindings = performance.bindings.getTree();
    for (int i = 0; i < bindings.getNumChildren(); ++i)
    {
        const auto block = bindings.getChild (i);
        if (block.getType() == bids::Block && block.getProperty (bids::type).toString() == "GraphAction" && block.getProperty ("action").toString() == "preset")
            if (const auto name = block.getProperty ("arg").toString(); name.isNotEmpty())
                presetNames.insert (name);
    }
    for (const auto& name : presetNames)
    {
        RigModel preset;
        if (RigModel::loadFromFile (presetDirectory.getChildFile (name + rigExtension), preset).failed())
        {
            copier.noteMissing ("preset " + name.toStdString());
            continue;
        }
        focuskeys::removeAll (preset.getTree());
        if (auto r = copier.collect (preset, "../"); r.failed())
            return r;
        const auto folder = report.folder.getChildFile ("presets");
        if (auto r = folder.createDirectory(); r.failed())
            return r;
        if (auto r = writeText (folder.getChildFile (name + rigExtension), preset.toJsonString()); r.failed())
            return r;
    }

    if (auto r = writeText (report.folder.getChildFile (performanceFile),
                            Performance::toJsonString (rig, performance.bindings, performance.name, performance.notes, performance.tempo, &performance.visuals));
        r.failed())
        return r;

    auto info = std::make_unique<yup::DynamicObject>();
    info->setProperty ("name", performance.name);
    info->setProperty ("exported", static_cast<yup::int64> (now.toMilliseconds()));
    return writeText (report.folder.getChildFile (infoFile), yup::JSON::toString (yup::var (info.release())));
}

/** When it was exported; -1 = not a finished export. */
yup::int64 exportTime (const yup::File& folder)
{
    const auto info = folder.getChildFile (infoFile);
    if (! info.existsAsFile() || ! folder.getChildFile (performanceFile).existsAsFile())
        return -1;
    yup::var parsed;
    if (yup::JSON::parse (info.loadFileAsString(), parsed).failed())
        return -1;
    return static_cast<yup::int64> (parsed.getProperty ("exported", -1));
}
} // namespace

yup::Result write (const Performance& performance, const yup::File& presetDirectory, const yup::File& parent, yup::Time now, Report& report)
{
    report = {};
    const auto name = yup::File::createLegalFileName (performance.name).trim();
    const auto folderName = now.formatted ("%Y-%m-%d %H.%M.%S") + (name.isEmpty() ? yup::String() : " " + name);
    report.folder = parent.getNonexistentChildFile (folderName, {}, false);
    if (auto r = report.folder.createDirectory(); r.failed())
        return r;
    const auto r = fill (performance, presetDirectory, now, report);
    if (r.failed())
        report.folder.deleteRecursively();  // only what this call made
    return r;
}

std::vector<yup::File> candidates (const yup::File& path)
{
    if (! path.isDirectory())
        return { path };
    if (exportTime (path) >= 0)
        return { path.getChildFile (performanceFile) };
    std::vector<std::pair<yup::int64, yup::File>> found;
    for (const auto& folder : path.findChildFiles (yup::File::findDirectories, false))
        if (const auto time = exportTime (folder); time >= 0 && ! folder.getFileName().startsWithChar ('.'))
            found.emplace_back (time, folder.getChildFile (performanceFile));
    std::stable_sort (found.begin(), found.end(), [] (const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<yup::File> files;
    for (const auto& f : found)
        files.push_back (f.second);
    return files;
}

} // namespace tubarig::playerexport
