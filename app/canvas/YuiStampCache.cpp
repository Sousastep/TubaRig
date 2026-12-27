// SPDX-License-Identifier: GPL-2.0-or-later
#include "YuiStampCache.h"

#include <TubaRigYui/TubaRigYui.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

namespace tubarig
{

namespace
{
constexpr int firstBucket = -8, lastBucket = 8;  // 2^(k/4): 0.25 .. 4, the canvas's zoom range

std::optional<yup::String> embedded (const yup::String& path)
{
    std::size_t size = 0;
    const auto* data = tubarig::TubaRigYui_find (path.toRawUTF8(), size);
    if (data == nullptr)
        return std::nullopt;
    return yup::String::fromUTF8 (reinterpret_cast<const char*> (data), static_cast<int> (size));
}
} // namespace

YuiStampCache::YuiStampCache (const char* resource, const char* drawingName, std::size_t maxBytes, std::size_t maxEntries)
    : resourceName (resource)
    , drawing (drawingName)
    , byteCap (maxBytes)
    , entryCap (maxEntries)
{
}

YuiStampCache::~YuiStampCache() = default;

namespace
{
YuiStampCache::PrivateScope* privateScope = nullptr;
}

YuiStampCache::PrivateScope::PrivateScope()
    : previous (privateScope)
{
    privateScope = this;
}

YuiStampCache::PrivateScope::~PrivateScope() { privateScope = previous; }

std::shared_ptr<YuiStampCache> YuiStampCache::shared (const char* resource, const char* drawingName)
{
    const auto name = std::string (resource) + "/" + drawingName;
    if (privateScope != nullptr)
    {
        auto& own = privateScope->caches[name];
        if (own == nullptr)
            own = std::make_shared<YuiStampCache> (resource, drawingName);
        return own;
    }
    // Weak, so the textures go with the last canvas, before the GPU device does
    static std::map<std::string, std::weak_ptr<YuiStampCache>> caches;
    if (auto alive = caches[name].lock())
        return alive;
    auto made = std::make_shared<YuiStampCache> (resource, drawingName);
    caches[name] = made;
    return made;
}

yup::String YuiStampCache::breakMode()
{
    const char* v = std::getenv ("TUBARIG_YUI_BREAK");
    return v != nullptr ? yup::String (v) : yup::String();
}

bool YuiStampCache::isReady()
{
    if (! loadTried)
        load();
    return ready;
}

void YuiStampCache::load()
{
    loadTried = true;
    const double t0 = yup::Time::getMillisecondCounterHiRes();
    const auto broken = breakMode();
    const auto path = broken == "missing" ? yup::String ("no-such-file.yui") : resourceName;

    yup::DataTree tree;
    if (auto text = embedded (path); ! text.has_value())
    {
        error = "resource not found: " + path;
    }
    else
    {
        if (broken == "broken")
            *text = text->replace ("drawing " + drawing + " {", "drawing " + drawing + " { rect { bounds: ; ");
        else if (broken == "compile")
            *text = text->replace ("fill: palette.face; }", "fill: palette.face.noSuchMethod (); }");
        const auto parsed = yup::YuiParser::parse (*text, [] (const yup::String& p) { return embedded (p); }, resourceName);
        if (! parsed.wasOk())
            error = "parse failed: " + parsed.diagnostics.front().toString();
        else
            for (int i = 0; i < parsed.document.getNumChildren(); ++i)
                if (auto c = parsed.document.getChild (i); c.getType() == yup::Identifier ("drawing") && c.getProperty ("name").toString() == drawing)
                    tree = c;
        if (error.isEmpty() && ! tree.isValid())
            error = "no drawing " + drawing + " in " + resourceName;
    }
    if (tree.isValid())
    {
        yup::DataTreeDiagnostic diagnostic;
        auto made = yup::DrawingStyle::create (proxy, tree, nullptr, &diagnostic);
        if (made.failed())
            error = "compile failed: " + made.getErrorMessage();
        else
            style = made.getReference();
    }
    ready = style != nullptr;
    loadMs = yup::Time::getMillisecondCounterHiRes() - t0;
    if (! ready)
        std::fprintf (stderr, "yui: %s: %s (the biome paints natively)\n", resourceName.toRawUTF8(), error.toRawUTF8());
}

void YuiStampCache::setAppearance (std::uint64_t newRevision, const yup::ThemePalette& palette)
{
    if (newRevision == revision)
        return;
    revision = newRevision;
    clear();
    ++stats.clears;
    proxy.setPalette (palette);
}

float YuiStampCache::bucketFor (float zoom) noexcept
{
    return std::exp2 (static_cast<float> (bucketIndex (zoom)) * 0.25f);
}

int YuiStampCache::bucketIndex (float zoom) noexcept
{
    // The bucket at or above the zoom: rendered larger and scaled down, never up (a hair of
    // tolerance so an exact bucket zoom isn't pushed to the next one by rounding)
    const float k = std::ceil (4.0f * std::log2 (std::max (zoom, 1.0e-3f)) - 1.0e-3f);
    return std::clamp (static_cast<int> (k), firstBucket, lastBucket);
}

float YuiStampCache::scaleOf (yup::Graphics& g)
{
    const auto t = g.getTransform();
    return g.getContextScale() * std::sqrt (std::abs (t.getDeterminant()));
}

std::size_t YuiStampCache::KeyHash::operator() (const Key& k) const noexcept
{
    std::uint64_t h = 1469598103934665603ull;
    for (auto x : k.v)
    {
        h ^= static_cast<std::uint64_t> (x);
        h *= 1099511628211ull;
    }
    return static_cast<std::size_t> (h);
}

const YuiStampCache::Entry* YuiStampCache::find (const Key& key)
{
    const auto it = entries.find (key);
    if (it == entries.end())
        return nullptr;
    ++stats.hits;
    lru.splice (lru.begin(), lru, it->second.use);
    return &it->second;
}

bool YuiStampCache::draw (yup::Graphics& g, const Entry& e, yup::Rectangle<float> dest) const
{
    if (e.texture == nullptr)
        return false;
    // The stamp was rendered at the bucket: the margin scales with the rest
    const float sx = dest.getWidth() / e.size.getWidth(), sy = dest.getHeight() / e.size.getHeight();
    g.drawTexture (e.texture, { dest.getX() - e.margin * sx, dest.getY() - e.margin * sy,
                                dest.getWidth() + 2.0f * e.margin * sx, dest.getHeight() + 2.0f * e.margin * sy });
    return true;
}

bool YuiStampCache::render (yup::Graphics& g, const Key& key, yup::Size<float> size, float margin, yup::Rectangle<float> dest,
                            const std::function<void (yup::Graphics&)>* painter)
{
    if (size.getWidth() <= 0.0f || size.getHeight() <= 0.0f)
        return false;
    ++stats.misses;
    const double t0 = yup::Time::getMillisecondCounterHiRes();
    // Rendered at the device's scale for the size it is drawn at: one texel per physical pixel
    // at the bucket zoom
    const float scale = scaleOf (g);
    const int pw = static_cast<int> (std::ceil ((size.getWidth() + 2.0f * margin) * scale));
    const int ph = static_cast<int> (std::ceil ((size.getHeight() + 2.0f * margin) * scale));
    if (pw <= 0 || ph <= 0 || pw > 8192 || ph > 8192)
        return false;

    Entry entry;
    entry.canvas = yup::GpuCanvas::create (g.getGraphicsContext(), pw, ph);
    if (entry.canvas == nullptr)
        return false;
    {
        auto& cg = entry.canvas->beginDraw ({}, scale);
        cg.addTransform (yup::AffineTransform::translation (margin, margin));
        if (painter != nullptr)
        {
            (*painter) (cg);
        }
        else
        {
            if (proxy.getWidth() != size.getWidth() || proxy.getHeight() != size.getHeight())
                proxy.setSize (size);
            style->paint (cg, *yup::ApplicationTheme::getGlobalTheme(), proxy);
        }
    }
    entry.texture = entry.canvas->asTexture();
    entry.size = size;
    entry.margin = margin;
    entry.bytes = static_cast<std::size_t> (pw) * static_cast<std::size_t> (ph) * 4u;
    lru.push_front (key);
    entry.use = lru.begin();
    stats.bytes += entry.bytes;
    const auto& stored = entries.insert_or_assign (key, std::move (entry)).first->second;
    stats.entries = entries.size();
    stats.renderMs += yup::Time::getMillisecondCounterHiRes() - t0;
    const bool ok = draw (g, stored, dest);
    evict();
    return ok;
}

void YuiStampCache::evict()
{
    // Never the one just drawn (front)
    while ((stats.bytes > byteCap || entries.size() > entryCap) && lru.size() > 1)
    {
        const auto it = entries.find (lru.back());
        if (it != entries.end())
        {
            stats.bytes -= it->second.bytes;
            entries.erase (it);
        }
        lru.pop_back();
        ++stats.evictions;
    }
    stats.entries = entries.size();
}

void YuiStampCache::clear()
{
    entries.clear();
    lru.clear();
    stats.bytes = 0;
    stats.entries = 0;
}

void YuiStampCache::resetStats() noexcept
{
    const auto bytes = stats.bytes;
    const auto n = stats.entries;
    stats = {};
    stats.bytes = bytes;
    stats.entries = n;
}

} // namespace tubarig
