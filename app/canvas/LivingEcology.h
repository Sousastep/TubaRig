// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Step 7B, the living biomes' ecology (build/biome-evidence/step7b-ecology/step7b-codex-ecology-spec.md):
// where ornaments grow on a box, how each one lives and lets go of what it sheds, and the one small
// animal that explores each world's open floor.
//
// Everything here is a pure function of the patch (box ids, sizes and ports, cable routes), the view
// where the spec asks for it, and the biome clock: time 0 is the resting composition and every period
// divides 3600 s. No yup_gui (tests include the .cpp directly): canvas units, +y down, angles in
// radians unless a name says degrees.

#include "app/canvas/CordGeometry.h"
#include "app/canvas/RouteCurve.h"

#include <array>
#include <climits>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace tubarig::ecology
{
inline constexpr float tau = 6.2831853f;
inline constexpr float degrees = tau / 360.0f;

/** Smoothstep of v across [lo, hi]. */
float smooth (float lo, float hi, float v) noexcept;
/** E (q) = sin^2 (pi q). */
float bump (float q) noexcept;
/** fract (t / period + phase), 0 <= u < 1, exact at the 3600 s wrap for periods dividing it. */
float cycle (double t, double period, float phase) noexcept;
/** A hash of a stable id and some delimited attributes, as 0 <= h < 1. */
float hashUnit (std::string_view id, std::initializer_list<int> attributes) noexcept;
/** True when every coordinate is finite. */
bool finite (CordPoint p) noexcept;
bool finite (CordRect r) noexcept;
/** Distance from p to a rectangle (0 inside). */
float rectDistance (CordPoint p, CordRect r) noexcept;
/** True when the segment a-b passes through the rectangle. */
bool segmentHitsRect (CordPoint a, CordPoint b, CordRect r) noexcept;
bool rectsOverlap (CordRect a, CordRect b) noexcept;
CordRect inflate (CordRect r, float by) noexcept;

//==============================================================================
/** x' = a x + c y + tx, y' = b x + d y + ty. */
struct Affine
{
    float a = 1.0f, b = 0.0f, c = 0.0f, d = 1.0f, tx = 0.0f, ty = 0.0f;

    CordPoint operator() (float x, float y) const noexcept { return { a * x + c * y + tx, b * x + d * y + ty }; }
    CordPoint operator() (CordPoint p) const noexcept { return (*this) (p.x, p.y); }
    /** A direction: no translation. */
    CordPoint vector (float x, float y) const noexcept { return { a * x + c * y, b * x + d * y }; }
    /** This after `inner`: (A * B) (p) = A (B (p)). */
    Affine operator* (const Affine& m) const noexcept
    {
        return { a * m.a + c * m.b, b * m.a + d * m.b, a * m.c + c * m.d, b * m.c + d * m.d, a * m.tx + c * m.ty + tx, b * m.tx + d * m.ty + ty };
    }
    float determinant() const noexcept { return a * d - b * c; }
    /** The mean length a unit becomes. */
    float unit() const noexcept;

    static Affine translation (float x, float y) noexcept { return { 1.0f, 0.0f, 0.0f, 1.0f, x, y }; }
    static Affine translation (CordPoint p) noexcept { return translation (p.x, p.y); }
    static Affine rotation (float radians) noexcept;
    static Affine scaling (float sx, float sy) noexcept { return { sx, 0.0f, 0.0f, sy, 0.0f, 0.0f }; }
    static Affine scaling (float s) noexcept { return scaling (s, s); }
};

/** An absolute SVG path of M, L, C and Z (implicit repeats allowed): one point per move or line,
    three per cubic. */
struct Shape
{
    enum class Op : std::uint8_t { move, line, cubic, close };
    std::vector<Op> ops;
    std::vector<CordPoint> points;

    bool empty() const noexcept { return ops.empty(); }
    void clear() noexcept { ops.clear(); points.clear(); }
    void moveTo (CordPoint p) { ops.push_back (Op::move); points.push_back (p); }
    void lineTo (CordPoint p) { ops.push_back (Op::line); points.push_back (p); }
    void cubicTo (CordPoint c0, CordPoint c1, CordPoint end) { ops.push_back (Op::cubic); points.insert (points.end(), { c0, c1, end }); }
    void close() { ops.push_back (Op::close); }
    /** The bounds of its control points under m. */
    CordRect bounds (const Affine& m = {}) const noexcept;
};

/** Parses an absolute SVG path (M, L, C, Z); anything else ends it. */
Shape parseShape (std::string_view svg);

/** Every drawing of the spec, parsed once (drawing units). */
struct ShapeBook
{
    // Mossgrove: the blade B(10) along +x, its sunlit fold, rib and veins; stems and the frond body
    Shape blade, fold, rib, veinsNear, veinsFar, stemBroad, stemPair, frond, frondSun, flutterStalk, petiole;
    // Sporeglow: stalks (foot frame), caps (lip-centre frame), their lower lips, the tumbling stub
    Shape stalk, bellStalk, dome, domeLip, bell, bellLip, stub;
    // Woodland squirrel (nose right)
    Shape tail, tailCurl, ear, head, tailStripes;
    // Luna moth (right wings, head up)
    Shape hind, fore, feeler;
    // Koi, in (s, transverse) coordinates
    Shape pectoral, tailLobe;
};
const ShapeBook& shapes();

//==============================================================================
enum class World : std::uint8_t { mossgrove, sporeglow, clearwater };
enum class Edge : std::uint8_t { top, bottom };

/** The variants of each world (Site::variant). */
namespace variant
{
inline constexpr int broad = 0, pair = 1, frond = 2;   // Mossgrove leaves
inline constexpr int dome = 0, bell = 1, baby = 2;     // Sporeglow toadstools
inline constexpr int drop = 0, micro = 1;              // Clearwater: a lower drop, a top microcluster
} // namespace variant

/** One ornament's seat on a box. Positions are box units from the box's top-left. */
struct Site
{
    float x = 0.0f;
    Edge edge = Edge::top;
    int variant = 0;
    float scale = 1.0f, flip = 1.0f, sign = 1.0f;  // uniform size; mirror x; side a shed piece travels to
    double period = 20.0;
    float phase = 0.0f;
    float seed = 0.0f;   // a spare independent h
    int stratum = 0;
    CordRect ink {};     // the mature swept envelope, sway and lean included
    /** Clearwater drops: how far a drop may fall (<= 34 u); < 0 when it may not (it stays a bead). */
    float fallRoom = 34.0f;
};

/** How many seats a box of this width may hold (1-2 narrow, 2-4 medium, 4-7 wide). */
int siteBudget (float width) noexcept;

/** The seats of one box: stratified-jittered across [7, W - 7] of each eligible edge, clear of
    every port by 6 u, of each other by 11 u and of Mossgrove's root curls. Stable for a box id, its
    size and its port counts. */
std::vector<Site> generateBoxSites (World, const CordGeometry::Box&);

/** The mature swept envelope of a seat (box units), as generateBoxSites checks it. */
CordRect siteEnvelope (World, const Site&, float boxHeight);

/** Exclusion radius about each port centre. */
inline constexpr float portExclusion = 6.0f;
/** True when the envelope keeps portExclusion from every port. */
bool clearOfPorts (CordRect ink, const CordGeometry::Box&) noexcept;

//==============================================================================
// Mossgrove leaves

struct LeafState
{
    float u = 0.5f;        // through the cycle
    float grow = 1.0f;     // stems and seats
    float lean = 0.0f;     // radians, outward
    float warm = 0.0f;     // the shedding blade: 0 green .. 1 autumn
    float shrink = 1.0f;   // what stays behind after the release
    bool released = false; // the largest blade has let go
    float q = 0.0f;        // through the flight
    float alpha = 1.0f;    // of the flying leaf
    CordPoint drift {};    // canvas units
    float spin = 0.0f, foreshorten = 1.0f;
    double releaseTime = 0.0;
};

/** How far a shed leaf drifts: down to just past the bottom of the visible canvas. */
float leafFallDistance (float anchorY, float canvasBottom) noexcept;

/** A leaf's life at time t. `still`: the Visuals canvas (always mature, never sheds). */
LeafState evalLeaf (const Site&, double t, float fallDistance, bool still) noexcept;

struct MossPose
{
    LeafState life;
    Affine stem;                      // the stem's (or frond body's) frame, box units
    std::array<Affine, 3> blades {};  // B(10) frames: B(L) is the blade scaled by L / 10
    std::array<float, 3> lengths {};
    int bladeCount = 0;
    float stemWidth = 0.95f;
    bool hasStem = true, frond = false;
};

/** Every attached piece of a Mossgrove seat at time t (box units). The released blade isn't in it. */
MossPose poseMoss (const Site&, float boxHeight, double t, float motion, bool still);

/** The flying leaf in canvas units (B(10) frame) and its life; false when nothing flies. */
bool flyingLeaf (const Site&, CordPoint boxOrigin, float boxHeight, double t, float motion, float canvasBottom, Affine& blade, LeafState& life);

//==============================================================================
// Sporeglow toadstools

struct CapState
{
    float u = 0.5f, grow = 1.0f, lean = 0.0f, shrink = 1.0f;
    bool released = false;
    float q = 0.0f, alpha = 1.0f;
    CordPoint offset {};      // tumble travel, canvas units
    float roll = 0.0f, squash = 1.0f;
    double releaseTime = 0.0;
    float sporeAge = -1.0f;   // seconds since separation while the puff shows, else < 0
};

CapState evalMushroom (const Site&, double t, bool still) noexcept;

struct SporePose
{
    CapState life;
    Affine stalk, cap;            // stalk: foot frame; cap: lip centre C (box units)
    float half = 5.4f;            // the cap's half width a (cap units)
    bool bell = false, baby = false, capAttached = true;
    Affine babyStalk, babyCap;
    CordPoint glow {};            // centre of the shared glow (box units)
    float glowRadius = 6.0f;
};

SporePose poseSpore (const Site&, float boxHeight, double t, float motion, bool still);
/** The top of a cap (cap units). */
CordPoint capCrown (bool bell) noexcept;
/** The tumbling cap (canvas units, C frame); false when none. */
bool tumblingCap (const Site&, CordPoint boxOrigin, float boxHeight, double t, float motion, Affine& cap, CapState& life);

struct Spore
{
    CordPoint at;
    float radius, alpha;
    bool cyan;
};
/** The eight spores from a separation (canvas units); returns how many show. */
int sporePuff (const Site&, CordPoint boxOrigin, float boxHeight, double t, float motion, std::array<Spore, 8>& out);

//==============================================================================
// Clearwater drops

struct DropState
{
    enum class Phase : std::uint8_t { condense, bead, neck, fall, splash };
    Phase phase = Phase::bead;
    float u = 0.5f, v = 0.5f;
    float scale = 1.0f;          // of the bead, with the site's
    float fall = 0.0f;           // distance fallen
    float fallAlpha = 1.0f;
    float roundness = 0.0f;
    std::array<float, 2> ringRadius {}, ringAlpha {};
    CordPoint impact {};         // box units, the rings' centre
    CordPoint centre {};         // box units, the falling drop's centre
    bool drips = true;
    double impactTime = 0.0;
};

DropState evalDroplet (const Site&, float boxHeight, double t, bool still) noexcept;

struct Bead
{
    CordPoint at;
    float radius, alpha;
};
/** The three coalescing microbeads (site units, origin on the film); alpha 0 outside condensation. */
std::array<Bead, 3> microBeads (const DropState&) noexcept;
/** The hanging bead's outline (site units, origin on the film, +y down): calm lens or necking. */
void hangingDrop (const DropState&, Shape& out);
/** The falling drop about its centre (site units). */
void fallingDrop (float roundness, Shape& out);
/** The site frame: origin on the film (x, H - 1) for a lower drop, (x, 1) mirrored for a microcluster. */
Affine waterFrame (const Site&, float boxHeight) noexcept;

//==============================================================================
/** A box's seats, regenerated only when its id, size or port counts change. */
class SiteTable
{
public:
    struct Entry
    {
        const CordGeometry::Box* box = nullptr;
        const std::vector<Site>* sites = nullptr;
    };

    /** Matches the table to the geometry (and recomputes drop fall room when boxes moved). */
    void sync (World, const CordGeometry&);
    std::span<const Entry> entries() const noexcept { return list; }
    const Entry* find (std::string_view id) const noexcept;
    std::uint64_t signature() const noexcept { return sig; }
    const CordGeometry* geometry() const noexcept { return geo; }

private:
    struct Cached
    {
        float width = -1.0f, height = -1.0f;
        int inputs = -1, outputs = -1;
        std::vector<Site> sites;
    };
    std::unordered_map<std::string, Cached> cache;
    std::vector<Entry> list;
    std::unordered_map<std::string, std::size_t> index;
    std::uint64_t sig = 0;
    const CordGeometry* geo = nullptr;
    World world = World::mossgrove;
};

/** A hash of what the ecology depends on in a geometry: ids, bounds, ports and routes. */
std::uint64_t geometrySignature (const CordGeometry&) noexcept;

/** Clearwater: the distance a drop of this seat may fall before something is in the way, its rings
    included (<= 34); < 0 when its rings can't fit at all. */
float dropFallRoom (const Site&, const CordGeometry::Box& owner, std::span<const CordGeometry::Box> boxes) noexcept;

//==============================================================================
// The animals

enum class CritterKind : std::uint8_t { squirrel, moth, koi, jellyfish, guineaPig, inchworm, scoutRobot, cyberLadybug, surveyDrone };

/** True for the six background explorers of Step 7D (Black Tide .. Callout): they visit static
    geometry (a crossing or a box corner), prefer cable-free homes and rest still at t = 0. */
constexpr bool isExplorer (CritterKind k) noexcept { return static_cast<int> (k) >= static_cast<int> (CritterKind::jellyfish); }

/** Something an animal may visit: a shed leaf, a mature cap, a falling cap or a splash. */
struct WorldEvent
{
    enum class Type : std::uint8_t { leaf, perch, fall, splash };
    Type type = Type::perch;
    double start = 0.0, end = 0.0;  // absolute seconds
    Site site {};
    CordPoint origin {};            // its box's top-left
    float boxHeight = 34.0f, canvasBottom = 0.0f, motion = 1.0f;
    /** Where it is at t (canvas units): a leaf's centre, a crown, a cap's lip centre, a splash. */
    CordPoint position (double t) const noexcept;
};

/** Every event in [from, to) whose seat lies in `region` (canvas units). */
void collectEvents (World, const SiteTable&, double from, double to, CordRect region, float canvasBottom, float motion,
                    std::vector<WorldEvent>& out);

struct CritterParticle
{
    CordPoint at {};
    float radius = 0.0f, alpha = 0.0f, angle = 0.0f;
    std::uint8_t tone = 0;  // alternating colours
};

/** Step 7E (build/biome-evidence/step7e-critters-interactive/step7e-codex-spec.md): what an animal is
    busy with. roam: its ordinary minute (strolls, rests, ornament encounters). */
enum class CritterAction : std::uint8_t { roam, inspectBox, inspectCable, sprintToFood, eatFood };

/** Each kind's interactive numbers (spec §3, §4, §5). */
struct CritterTuning
{
    float dash;            // sprint speed, x traitsOf (kind).chase
    float standOff;        // d: the sprint stops k d before the food
    float period;          // P: seconds per sprint gait cycle
    float eatSeconds;      // how long a meal lasts
    int bites;             // n
    int eatBurst;          // particles per bite
    float trailInterval, trailLife;  // one trail particle per interval while sprinting
    float boxStandOff, cableStandOff; // d of inspectBox / inspectCable (canvas units, not scaled)
};
CritterTuning critterTuning (CritterKind) noexcept;

/** How long a box or cable inspection holds (seconds). */
inline constexpr double inspectionHold = 2.4;
/** A cable inspection's travelling marks sit this far off the cable's centre (half width + .8). */
inline constexpr float inspectCableMargin = 2.6f;

struct CritterPose
{
    bool visible = false;
    CordPoint at {};          // squirrel: body centre; moth: thorax; koi: nose
    float alpha = 0.0f;       // its fade-in after moving home (the painter adds the zoom fade)
    float scale = 1.0f;       // canvas units per drawing unit
    float facing = 1.0f;      // squirrel: x mirror, easing through a turn
    float heading = 0.0f;     // direction of travel
    float speed = 0.0f;       // u/s
    float rest = 1.0f;        // 1 at rest .. 0 moving
    float stride = 0.0f;      // squirrel: strides (8 u each)
    float bob = 0.0f, tail = 0.0f, flick = 0.0f;
    float bank = 0.0f;        // moth: the body's lean
    float fore = 0.94f, hind = 0.94f;
    bool perched = false;
    float fin = 0.0f, sweep = 0.0f, wave = 0.0f;  // koi: pectorals, tail, body wave amplitude
    std::array<CordPoint, 8> spine {};            // koi stations s = 0, 1, 3, 6, 10, 14, 17, 18 (scaled)
    // The explorers (step7d-codex-critters-spec.md), reset each sample
    float pulse = 0.0f, arch = 0.0f, hop = 0.0f, wingOpen = 0.0f, lookAngle = 0.0f, blink = 0.0f;
    float scanPhase = -1.0f;  // 0 .. 1 through a scan, else -1
    float attention = 0.0f;   // W: how strongly it attends to its landmark (0 outside a visit)
    // Step 7E, reset each sample
    CritterAction action = CritterAction::roam;
    float actionPhase = 0.0f;      // 0 .. 1: sprint progress, food.eaten while eating, p through an inspection
    float actionAge = 0.0f;        // seconds into the action
    float actionDuration = 0.0f;   // its whole length when known
    CordPoint actionTarget {};     // the food's centre, the inspected box edge point or cable point
    CordPoint actionTangent { 1.0f, 0.0f };  // to the food (D), the box edge's outward normal, the cable's tangent
    int actionCordIndex = -1;      // inspectCable: the run (so a painter may resample Y (t, n))
    float actionCordDist = 0.0f;   // inspectCable: arc distance of T on that run
    float actionCordSide = 1.0f;   // inspectCable: +1 / -1, the side of the run's left normal it is on
};

/** The koi's spine stations (drawing units aft of the nose) and half widths. */
inline constexpr std::array<float, 8> koiStations { 0.0f, 1.0f, 3.0f, 6.0f, 10.0f, 14.0f, 17.0f, 18.0f };
inline constexpr std::array<float, 8> koiHalfWidths { 0.0f, 1.95f, 3.0f, 3.45f, 2.8f, 1.6f, 0.85f, 0.73f };

struct CritterPlan
{
    struct Leg
    {
        double t0, t1;  // minute seconds
        float s0, s1;   // path arc
        float period = 0.0f;  // the inchworm: seconds per reach-arch-pull cycle (0: ramped glide)
        int cycles = 0;
    };
    struct Encounter
    {
        double ta, tc, tl, tb;  // leave the route, contact, let go, back on it (minute seconds)
        WorldEvent event;
        CordPoint offset;       // from the target to the animal's position at contact
        float phase;            // a circling start angle
        bool circle;
    };
    std::vector<CordPoint> path;
    std::vector<float> arc;
    std::vector<Leg> legs;
    std::vector<Encounter> encounters;
    double start = 0.0;
    float length = 0.0f;
    // A trek ends its minute somewhere else, which is home from the next one on; an ordinary stroll
    // comes back (end is home, open false)
    bool open = false;
    CordPoint end {};
    float endHeading = 0.0f;
    // The explorers' one visit: the leg arriving at it (-1 absent), what it looks at, and its span
    // [tc, tl] (minute seconds). A gesture stop (the pig's or beetle's first ordinary stop when there
    // is no landmark) has a span but no landmark: W stays 0 there.
    int visitLeg = -1;
    CordPoint visitTarget {};
    double visitStart = -1.0, visitEnd = -1.0;
    bool visitLandmark = false, visitScan = false;
    std::vector<CordRect> obstacles;  // the padded boxes the plan was checked against (particle births)

    /** Step 7E: up to two inspections this minute (a box edge, a cable), each at an interior stop. */
    struct Inspection
    {
        CritterAction type = CritterAction::inspectBox;
        int leg = -1;                     // the leg arriving at its viewpoint
        double t0 = -1.0, t1 = -1.0;      // the hold (minute seconds)
        CordPoint target {};              // T
        CordPoint tangent { 1.0f, 0.0f }; // U: the edge's outward normal, or the cable's unit tangent
        CordPoint viewpoint {};           // V
        float standOff = 0.0f;            // d
        int boxIndex = -1;                // inspectBox: the box (geometry index)
        CordRect box {};                  // inspectBox: its bounds when planned
        int cordIndex = -1;               // inspectCable: the run
        float cordDist = 0.0f, cordSide = 1.0f;
        /** inspectCable: Y (t, 0) and the side's unit normal at t = -9 .. 9 (canvas units). */
        std::array<CordPoint, 19> along {}, normals {};
    };
    std::array<Inspection, 2> inspections {};
    int inspectionCount = 0;
    CritterKind kind = CritterKind::squirrel;  // what it was built for (inspection offsets)
    float motion = 1.0f;
};

struct CritterState
{
    bool hasHome = false;
    CordPoint home {};
    float homeHeading = 0.0f, roam = 120.0f, scale = 1.0f;
    CordRect area {};  // where it strolls: the view, or the whole patch where the view follows it
    CordPoint cameFrom {};  // where its last trek began: the next one leads elsewhere
    int serial = 0;
    double fadeStart = -1.0e9, lastT = -1.0;
    std::uint64_t homeSignature = 0;

    long long planMinute = LLONG_MIN;
    std::uint64_t planKey = 0;
    CritterPlan plan;

    // While the canvas is edited or scrolled, a minute's plan goes on until something is in its way:
    // then the animal starts a calm minute from where it is (resettle)
    std::uint64_t planScene = 0;            // what the plan was last checked against
    int planBottom = 0;                     // the view's bottom, in 32 u steps, when it was built
    std::vector<CordRect> planBoxes;        // the boxes it was built among
    std::vector<CordRect> movedBoxes;       // those not where they were then (padded)
    CordPoint base {};                      // where it is without the slip below
    bool resettled = false;
    /** What is left of the last resettling: where it was drawn less where it is, easing out. */
    struct Slip
    {
        bool active = false;
        CordPoint at {};
        std::array<CordPoint, 8> spine {};
        float heading = 0.0f, bank = 0.0f;
    } slip;
    /** The koi's body between frames: the direction of each piece of its spine, nose first, unwrapped
        (neighbours never differ by more than a bend), so a reversal is a turn and not a flip. */
    struct KoiBody
    {
        bool valid = false;
        double t = 0.0;              // the clock it was last moved at
        std::array<float, 7> angle {};
        float turn = 0.0f;           // the way round it is turning (0: neither)
    } koiBody;
    double now = 0.0;                // this sample's clock

    CritterPose pose;
    std::array<CritterParticle, 16> particles {};
    int particleCount = 0;

    /** Step 7E: food dropped by a click, eaten nearest first. dropTime < 0: it has already landed
        (handed over from another biome). */
    struct FoodItem
    {
        bool active = false;
        CordPoint at {};
        double dropTime = 0.0;
        float eaten = 0.0f;
        bool settled = false;  // nudged clear of the boxes
    };
    static constexpr int maxFood = 4;
    std::array<FoodItem, maxFood> foods {};

    // The sprint to one food and the meal (absolute clock seconds; elapsed through wrapDelta)
    std::vector<CordPoint> feedPath;
    std::vector<float> feedArc;
    std::vector<CordRect> feedRects;  // scratch: the boxes a sprint is checked against
    bool feeding = false, feedRetarget = false;
    int feedIndex = -1;
    double feedStart = 0.0, feedArrive = 0.0, feedEatEnd = 0.0;
    CordPoint feedStop {}, feedDir { 1.0f, 0.0f };
    float feedLength = 0.0f, feedSpeed = 0.0f, feedRamp = 0.0f, feedHeading0 = 0.0f;
    int feedCycles = 0;
    float feedPeriod = 0.0f;
    std::uint64_t feedSignature = 0;
    bool feedLoose = false;     // the only way there leads close by a box, or underneath one
    bool feedFromPlan = false;  // the sprint broke off this minute's plan at feedPlanTm (the koi's trail)
    double feedPlanTm = 0.0;

    // A biome switch hands the animal over at this point (placeCritterAt)
    bool hasSeed = false;
    CordPoint seedPos {};
    float seedHeading = 0.0f;
    /** Added to the clock for planning: the minute restarts calmly where the animal was seeded or
        finished eating. 0 otherwise (the plan is then a pure function of the time). */
    double phaseOffset = 0.0;
    std::array<CordPoint, 24> history {};  // the koi's recent path by arc length, nose first
    int historyCount = 0;

    /** The explorers' still frame (t = 0): a fresh home picked for this kind, geometry, view and zoom,
        kept apart from the live home, serial, plan and fade. */
    struct Still
    {
        std::uint64_t key = 0;
        bool valid = false, found = false;
        CordPoint home {};
        float heading = 0.0f;
    } still;
};

/** From this zoom on (the deepest) the canvas scrolls after the animal, so it roams the whole patch;
    below it, the visible part. */
inline constexpr float followZoom = 3.99f;

struct CritterInput
{
    CritterKind kind = CritterKind::squirrel;
    double t = 0.0;
    CordRect view {};                      // the visible canvas, canvas units
    float zoom = 1.0f;
    const CordGeometry* geo = nullptr;
    std::uint64_t signature = 0;           // geometrySignature
    bool ornaments = true;                 // shed pieces show (F1 > 0): encounters are allowed
    float motion = 1.0f;                   // Clock::motion: .5 on the Visuals canvas
};

using EventSource = std::function<void (double from, double to, CordRect region, std::vector<WorldEvent>&)>;

/** How far an animal reaches from its position (canvas units, at its scale). */
float critterReach (CritterKind, float scale) noexcept;

/** Moves an animal to time t: keeps or picks its home, plans its minute's stroll and encounters,
    and fills its pose and particles. Deterministic: the same patch, view and t give the same pose,
    whatever came before but where home is (a minute's trek moves it), until it is
    seeded or fed or a box moves into its way. It never jumps for an edit: it carries on, or makes
    way and starts again from there. Food preempts everything; t = 0 never touches the food. */
void updateCritter (CritterState&, const CritterInput&, const EventSource&);

/** Hands an animal over at a canvas point (a biome switch): at t = 0 it rests there; the first
    live sample makes it home and starts a calm minute from it, with no fade. */
void seedCritter (CritterState&, CordPoint pos, float heading) noexcept;

/** Queues food at a canvas point: the first free slot, else the oldest is replaced. False when the
    point isn't finite. timeSeconds < 0: already landed. The animal reaches it wherever it is: round
    the boxes, close by them in a narrow gap, behind them if there is no other way. */
bool dropCritterFood (CritterState&, CordPoint pos, double timeSeconds) noexcept;

/** Seconds since a food landed began (large when it was handed over already landed). */
float foodAge (const CritterState::FoodItem&, double timeSeconds) noexcept;

/** Where food `index` is drawn now (canvas units): where it landed, or on its way into the animal's
    intake while it is eaten (spec §2, §4). */
CordPoint foodCentre (const CritterState&, CritterKind, int index, float motion) noexcept;

/** One exact step of a critically damped spring of angular frequency omega toward target. */
CordPoint stepCriticallyDamped (CordPoint current, CordPoint target, CordPoint& vel, float omega, float dt) noexcept;

} // namespace tubarig::ecology
