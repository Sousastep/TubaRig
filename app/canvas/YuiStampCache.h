// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Cached YUI stamps for the canvas biomes (PLAN_BIOMES §5, build/biome-evidence/step1-opus-yui.md):
// a drawing from the app's embedded .yui resources is rendered once per distinct state into a
// GpuCanvas texture, and every later paint draws the texture. App only (GUI thread): never
// engine/, shared/ or the tools.
//
// Zoom is quantised into buckets (2^(k/4), 0.25 .. 4): a stamp is rendered at the bucket at or
// above the canvas zoom and drawn scaled into the exact screen rectangle (bilinear, at most
// 2^(1/4) down), so a continuous zoom hits the cache instead of rasterising every frame.
// Memory is bounded (LRU by texture bytes and entries) and the cache empties when the
// appearance revision changes (biome, theme or accessibility).

#include <yup_gui_markup/yup_gui_markup.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>

namespace tubarig
{

class YuiStampCache
{
public:
    /** What a stamp depends on, besides the appearance (a revision change clears everything). */
    struct Key
    {
        std::array<std::int64_t, 12> v {};
        bool operator== (const Key& other) const noexcept { return v == other.v; }
    };

    /** v[0] of every key: what kind of stamp it is, so a drawing's faces and the native tiles
        sharing its cache never collide. A biome adding another kind takes the next number. */
    enum Kind : std::int64_t { faceKind = 1, tileKind = 2 };

    /** A face's state word (step3-codex-review-and-specs.md §2.2): selected | error << 1 |
        category << 2 (3 bits) | lod << 5 (2 bits) | visuals << 7. Pick the LOD from the actual
        zoom (not the bucket) so a bucket spanning a threshold never reuses the wrong artwork. */
    static constexpr std::int64_t faceFlags (bool selected, bool error, int category = 0, int lod = 0, bool visuals = false) noexcept
    {
        return (selected ? 1 : 0) | (error ? 2 : 0) | ((category & 7) << 2) | ((lod & 3) << 5) | ((visuals ? 1 : 0) << 7);
    }

    /** The key of a box face: its canvas size (quarter units), ports, port masks, faceFlags, the
        zoom bucket and the device scale (quarters). One layout for every biome's faces. */
    static Key faceKey (float canvasW, float canvasH, int numInputs, int numOutputs, int modIn, int modOut,
                        int connIn, int connOut, std::int64_t flags, int bucket, float scale) noexcept
    {
        return { { faceKind, std::lround (canvasW * 4.0f), std::lround (canvasH * 4.0f), numInputs, numOutputs,
                   modIn, modOut, connIn, connOut, flags, bucket, std::lround (scale * 4.0f) } };
    }

    /** The drawing named `drawingName` in the embedded resource `resource` ("drafting.yui"). It
        is loaded and compiled on first use; nothing reads the source tree. */
    YuiStampCache (const char* resource, const char* drawingName, std::size_t maxBytes = 32u << 20, std::size_t maxEntries = 512);
    ~YuiStampCache();

    /** One cache per drawing, shared by every canvas while any of them holds it. Inside a
        PrivateScope: the scope's own cache instead, never the one the live canvases share. */
    static std::shared_ptr<YuiStampCache> shared (const char* resource, const char* drawingName);

    /** While one lives (GUI thread, nested scopes allowed), shared() hands out caches owned by it
        and the renderers made then: the Biome Gallery's previews render without adding to,
        evicting or clearing the live canvas's stamps, and their textures go with the scope and
        those renderers. */
    class PrivateScope
    {
    public:
        PrivateScope();
        ~PrivateScope();
        PrivateScope (const PrivateScope&) = delete;
        PrivateScope& operator= (const PrivateScope&) = delete;

    private:
        friend class YuiStampCache;
        PrivateScope* previous = nullptr;
        std::unordered_map<std::string, std::shared_ptr<YuiStampCache>> caches;
    };

    /** True once the drawing parsed and compiled. False: the biome paints natively (getError says why). */
    bool isReady();
    const yup::String& getError() const noexcept { return error; }
    double getLoadMs() const noexcept { return loadMs; }

    /** Clears the stamps and sets the palette the drawing reads when `revision` changed. */
    void setAppearance (std::uint64_t revision, const yup::ThemePalette& palette);
    std::uint64_t getRevision() const noexcept { return revision; }

    /** The bucket (>= zoom where possible) a stamp for this zoom is rendered at, and its index. */
    static float bucketFor (float zoom) noexcept;
    static int bucketIndex (float zoom) noexcept;

    /** Physical pixels per logical pixel of g (display scale times any scaling transform). */
    static float scaleOf (yup::Graphics& g);

    /** Draws a YUI stamp. `size` is the component size at the bucket zoom and `margin` what it
        paints outside it (bucket px); `dest` the screen rectangle the component maps to. On a
        miss `setup (component)` sets the drawing's properties first. False if it couldn't draw
        (not ready, no GPU canvas): the caller paints natively. */
    template <class Setup>
    bool stamp (yup::Graphics& g, const Key& key, yup::Size<float> size, float margin, yup::Rectangle<float> dest, Setup&& setup)
    {
        if (const auto* e = find (key))
            return draw (g, *e, dest);
        if (! isReady())
            return false;
        setup (proxy);
        return render (g, key, size, margin, dest, nullptr);
    }

    /** The same cache for a native painter (decoration tiles): `paint (g)` draws in bucket px. */
    template <class Paint>
    bool stampNative (yup::Graphics& g, const Key& key, yup::Size<float> size, float margin, yup::Rectangle<float> dest, Paint&& paint)
    {
        if (const auto* e = find (key))
            return draw (g, *e, dest);
        const std::function<void (yup::Graphics&)> painter = std::forward<Paint> (paint);
        return render (g, key, size, margin, dest, &painter);
    }

    struct Stats
    {
        std::int64_t hits = 0, misses = 0, evictions = 0, clears = 0;
        std::size_t entries = 0, bytes = 0;
        double renderMs = 0.0;
    };
    const Stats& getStats() const noexcept { return stats; }
    void resetStats() noexcept;

    /** Dev and test hook: TUBARIG_YUI_BREAK=missing|broken|compile simulates a failed resource. */
    static yup::String breakMode();

private:
    struct Entry
    {
        yup::GpuCanvas::Ptr canvas;
        yup::GpuTexture::Ptr texture;
        yup::Size<float> size;
        float margin = 0.0f;
        std::size_t bytes = 0;
        std::list<Key>::iterator use;
    };
    struct KeyHash
    {
        std::size_t operator() (const Key& k) const noexcept;
    };

    const Entry* find (const Key& key);
    bool draw (yup::Graphics& g, const Entry& e, yup::Rectangle<float> dest) const;
    bool render (yup::Graphics& g, const Key& key, yup::Size<float> size, float margin, yup::Rectangle<float> dest,
                 const std::function<void (yup::Graphics&)>* painter);
    void evict();
    void clear();
    void load();

    yup::String resourceName, drawing;
    std::size_t byteCap, entryCap;
    bool loadTried = false, ready = false;
    yup::String error;
    double loadMs = 0.0;
    yup::Component proxy;
    yup::DrawingStyle::Ptr style;
    std::uint64_t revision = ~std::uint64_t {};

    std::unordered_map<Key, Entry, KeyHash> entries;
    std::list<Key> lru;  // most recent first
    Stats stats;
};

} // namespace tubarig
