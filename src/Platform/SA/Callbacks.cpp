#include "Platform/SA/Addresses.h"
#include <cmath>
#include <tuple>
#include "Platform/SA/Host.h"
#include "Platform/SA/CrashReport.h"
#include "Platform/SA/TxdStore.h"
#include "Platform/SA/Pickup.h"
#include "Platform/SA/VehicleRender.h"
#include "Platform/SA/BuildingRender.h"
#include "Platform/SALF/Settings.h"
#include "Renderer/Coronas.h"
#include "Core/Game.h"
#include "Debug/Probe.h"
namespace stories
{
    bool swimTest = false;
    short testForkAxis = 0, testReverse = 0;
    void ApplySmokeDriveByPad(const CGame& game);
    extern "C" void VcsMissionPad()
    {
        if (const auto& game = Current(); game && game->m_bSmoke)
            ApplySmokeDriveByPad(*game);
        if (const auto& game = Current(); game && game->m_PadTest.enabled)
            game->ApplyPadTest();
        if (const auto& game = Current(); game && (game->m_bTestMission || game->m_bTestLiberty))
            game->ApplyCampaignPad();
        if ((!swimTest && !testForkAxis && !testReverse) || *reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled) ||
            *reinterpret_cast<bool*>(sa::addr::MenuActive))
            return;
        auto pad = reinterpret_cast<short*>(sa::addr::PadState);
        if (swimTest)
        {
            pad[1] = -128;
            pad[16] = 255;
        }
        if (testForkAxis)
            pad[3] = testForkAxis;
        if (testReverse)
            pad[14] = testReverse;
    }
    std::unique_ptr<CGame>& Current()
    {
        static auto* s = new std::unique_ptr<CGame>();
        return *s;
    }
    CGame& GetGame()
    {
        auto& s = Current();
        if (!s)
            s = std::make_unique<CGame>();
        return *s;
    }

    namespace host
    {
        namespace
        {
            // Preserve SALF's existing targets for all other titles and special vision modes.
            using ColourFilterFn = void(__cdecl*)(u32, u32);
            using RadiosityFn = void(__cdecl*)(int, int, int, int);
            using HeatHazeFn = void(__cdecl*)(float, bool);
            using RippleFn = void(__cdecl*)(u32, float, float, float, float, float);
            HeatHazeFn originalHeatHaze;
            RippleFn originalRipple;
            using ReleaseRastersFn = void(__cdecl*)();
            ColourFilterFn originalColourFilter;
            RadiosityFn originalRadiosity;
            ReleaseRastersFn originalReleaseRasters;
            void(__cdecl* originalRenderClouds)();
            void(__cdecl* originalRenderCoronas)();
            using BulletSightFn = bool(__cdecl*)(const CVector&, const CVector&, void*, u8**, bool, bool, bool,
                                                 bool, bool, bool, bool, bool);
            BulletSightFn originalBulletSight;
            using PhotographFn = bool(__thiscall*)(void*, void*, const CVector*);
            PhotographFn originalPhotograph;
            struct tBulletInfo
            {
                int weapon;
                void* creator;
                float destroyTime;
                bool exists;
                CVector position, velocity;
                short damage;
            };
            static_assert(sizeof(tBulletInfo) == 0x2C && offsetof(tBulletInfo, exists) == 0xC &&
                          offsetof(tBulletInfo, position) == 0x10);
            void(__cdecl* originalSunAndMoon)();

            static_assert(sizeof(tRegisteredCorona) == 0x3C && offsetof(tRegisteredCorona, id) == 0xC &&
                          offsetof(tRegisteredCorona, faded) == 0x30);
            using UpdateCoronaFn = void(__thiscall*)(tRegisteredCorona*);
            UpdateCoronaFn originalUpdateCorona;

            // SALF may relocate or enlarge the pool. Sample the actual entry updated by SA.
            void __fastcall OnUpdateCorona(tRegisteredCorona* corona, void*)
            {
                originalUpdateCorona(corona);
                if ((corona->id != 1 && corona->id != 2) || !booted || (!selected && !lcsSelected))
                    return;
                if (auto& game = Current(); game && !game->m_bStopped)
                {
                    auto& sun = game->m_SunIntensity;
                    (corona->id == 1 ? sun.core : sun.halo) = corona->faded;
                }
            }

            CPostEffects saTrails;

            bool SkipEffects()
            {
                auto active = [](uintptr_t addr) { return *reinterpret_cast<const bool*>(addr); };
                return active(sa::addr::MenuActive) || active(sa::addr::NightVision) ||
                       active(sa::addr::InfraredVision) || active(sa::addr::DarknessFilter) ||
                       active(sa::addr::CCTV);
            }

            void __cdecl OnRenderClouds()
            {
                if (probe::nativeReference)
                    return originalRenderClouds();
                auto& game = Current();
                if (!booted || (!selected && !lcsSelected) || !game || game->m_bStopped || !game->m_pWorld ||
                    !game->m_pWorld->CanSeeOutside() || SkipEffects() ||
                    *reinterpret_cast<const float*>(sa::addr::UnderWaterness) >= 1.f)
                    return originalRenderClouds();
                const auto& weather = game->m_pWorld->m_Weather;
                const auto& clouds = game->m_Clouds;
                if (weather.m_Graphics.m_Timecycle == eTimecycleSource::SA || !weather.m_bUpdated ||
                    std::ranges::find(clouds.m_apRasters, nullptr) != clouds.m_apRasters.end())
                    return originalRenderClouds();

                // Let SA draw the moon, stars and rainbow. Suppress only its additive low clouds.
                auto& colours = *reinterpret_cast<CWeather::Colours*>(sa::addr::CurrentColours);
                uint16_t low[3];
                std::copy_n(colours.clouds, 3, low);
                std::fill_n(colours.clouds, 3, 0);
                originalRenderClouds();
                std::copy_n(low, 3, colours.clouds);
                auto coverage = [](int id) { return float(id != 0 && id != 4 && id != 7); };
                clouds.Render(weather.m_Current,
                              std::lerp(coverage(weather.m_State.old), coverage(weather.m_State.next),
                                        weather.Transition()));
            }

            bool __fastcall OnTakePhotograph(void* weapon, void*, void* owner, const CVector* point)
            {
                using namespace sa::addr;
                const bool taken = originalPhotograph(weapon, owner, point);
                const auto& game = Current();
                if (!taken || !booted || (!selected && !lcsSelected) || !game || game->m_bStopped ||
                    !game->m_pWorld || !game->m_pWorld->IsLcs())
                    return taken;

                // CWeapon::TakePhotograph in LCS projects the ped origin plus 0.8,
                // not a bone. Its sight line ends at that point, even at full zoom.
                auto& world = *game->m_pWorld;
                const auto pool = *reinterpret_cast<u8**>(PedPool);
                const int width = *reinterpret_cast<int*>(ScreenWidth);
                const int height = *reinterpret_cast<int*>(ScreenHeight);
                if (!pool || width < 1 || height < 1)
                    return taken;
                const auto flags = *reinterpret_cast<const u8**>(pool + 4);
                const auto get = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed);
                const auto camera = CCoronas::CameraPosition();
                const auto from = camera + *reinterpret_cast<const CVector*>(CameraMatrixForward) * 2.f;
                const auto trace = reinterpret_cast<BulletSightFn>(ProcessLineOfSight);
                auto& photos = world.m_PhotographedPeds;
                std::erase_if(photos, [get](int ref) { return get(ref) == nullptr; });
                for (int slot = *reinterpret_cast<int*>(pool + 8) - 1; slot >= 0; --slot)
                {
                    if (flags[slot] & 0x80)
                        continue;
                    const int ref = (slot << 8) | flags[slot];
                    const auto ped = get(ref);
                    if (!ped)
                        continue;
                    const auto matrix = *reinterpret_cast<const u8**>(ped + 0x14);
                    auto target = *reinterpret_cast<const CVector*>(matrix ? matrix + MatrixPosition : ped + 4);
                    if ((target - camera).GetLength() >= 125.f)
                        continue;
                    target.z += .8f;
                    CVector screen{};
                    float scale{};
                    const bool framed = CCoronas::Project(target, screen, scale, false) &&
                                        screen.x > width * .1f && screen.x < width * .9f &&
                                        screen.y > height * .1f && screen.y < height * .9f;
                    alignas(4) u8 hit[44]{};
                    u8* entity = nullptr;
                    const bool visible = framed && (!trace(from, target, hit, &entity, true, true, true, true, true,
                                                          true, false, false) || entity == ped);
                    if (visible)
                        photos.insert(ref);
                    if (game->m_PadTest.enabled && world.m_Peds.m_Peds.Contains(ref))
                        game->m_Output << "PAD_FRAME actor=" << ref << " screen=" << screen.x / width << ","
                                       << screen.y / height << " visible=" << visible << " hit="
                                       << (entity ? int(*reinterpret_cast<unsigned short*>(entity + EntityModelOffset)) : -1)
                                       << std::endl;
                }
                return taken;
            }

            bool __cdecl OnBulletSight(const CVector& from, const CVector& to, void* point, u8** entity,
                                       bool buildings, bool cars, bool peds, bool objects, bool dummies,
                                       bool seeThrough, bool camera, bool shootThrough)
            {
                // Only CBulletInfo::Update's own trace. Preserve the collision
                // and impact effects, but stop the next physics step on 0544.
                const bool hit = originalBulletSight(from, to, point, entity, buildings, cars, peds, objects,
                                                     dummies, seeThrough, camera, shootThrough);
                const auto& game = Current();
                if (!booted || (!selected && !lcsSelected) || !game || game->m_bStopped || !game->m_pWorld)
                    return hit;
                const bool stop = hit && game->m_pWorld->m_bStopRifleBulletsAtBuildings && entity && *entity &&
                                  ((*entity)[sa::addr::EntityTypeOffset] & 7) == 1;
                if (!stop && !game->m_pWorld->IsLcs())
                    return hit;

                // SA passes copies on the stack. Match both endpoints so
                // two shots originating at the same muzzle stay independent.
                const float dt = .5f * *reinterpret_cast<const float*>(sa::addr::TimeStep);
                auto& bullets = *reinterpret_cast<tBulletInfo(*)[8]>(sa::addr::BulletInfos);
                for (auto& bullet : bullets)
                {
                    if (!bullet.exists || (bullet.weapon != 34 && bullet.weapon != 33) ||
                        std::memcmp(&from, &bullet.position, sizeof(CVector)) != 0)
                        continue;
                    if ((from + bullet.velocity * dt - to).GetLength() < .001f)
                    {
                        // SA publishes the final segment after this call. Its vectors persist
                        // between shots, so expose them to scripts for one update only.
                        if (bullet.weapon == 34)
                            game->m_pWorld->m_bSniperTrace = true;
                        if (stop)
                            bullet.exists = false;
                        break;
                    }
                }
                return hit;
            }

            // Filter at the SA call sites so a tutorial cannot replace an active
            // Stories hint or enter the brief history, regardless of language.
            void __cdecl NativeTutorial(const char* text, bool quick, bool permanent, bool brief)
            {
                if (!selected && !lcsSelected)
                    reinterpret_cast<void(__cdecl*)(const char*, bool, bool, bool)>(sa::addr::SetHelpMessage)(
                        text, quick, permanent, brief);
            }

            void(__thiscall* originalPlaceName)(void*);
            void __fastcall OnPlaceName(void* self, void*)
            {
                const auto& game = Current();
                if (!booted || (!selected && !lcsSelected) || !game || game->m_bStopped || !game->m_pWorld)
                    return originalPlaceName(self);
                // CUserDisplay still runs the native timers and vehicle name.
                // FindPlayerCoors uses the occupied vehicle when driving.
                CVector pos{};
                reinterpret_cast<CVector*(__cdecl*)(CVector*, int)>(sa::addr::FindPlayerCoors)(&pos, -1);
                auto& world = *game->m_pWorld;
                world.m_Zones.ProcessPlaceName(world, pos);
            }

            using BarFn = void(__cdecl*)(float, float, int, int, float, int, int, int, unsigned, unsigned);
            BarFn originalHealthChart;
            void __cdecl HealthChart(float x, float y, int width, int height, float progress, int add,
                                     int percent, int border, unsigned colour, unsigned increment)
            {
                if (const auto& game = Current(); booted && (selected || lcsSelected) && game && !game->m_bStopped && game->m_pWorld)
                    game->m_pWorld->m_Hud.m_nHealthBottom = int(std::lround(y)) + u8(height);
                originalHealthChart(x, y, width, height, progress, add, percent, border, colour, increment);
            }

            template <CHud::eComponent Slot, typename... Args> struct tHudDraw
            {
                using DrawFn = void(__cdecl*)(Args...);
                static inline DrawFn original;
                static void __cdecl Draw(Args... args)
                {
                    const auto& game = Current();
                    if (booted && (selected || lcsSelected) && game && !game->m_bStopped && game->m_pWorld)
                    {
                        auto& hud = game->m_pWorld->m_Hud;
                        const auto& hidden = hud.m_HiddenBy;
                        if constexpr (Slot == CHud::Clock)
                        {
                            // The Pricedown clock's upper stroke is below the
                            // PrintString origin. Use the current scaled edge.
                            const float scale = *reinterpret_cast<const float*>(0xC71A68);
                            const auto edge = *reinterpret_cast<const u8*>(0xC71A9B);
                            hud.m_nClockTop = int(std::lround(std::get<1>(std::tuple{args...}) + scale * edge));
                        }
                        // SA calls both functions even when a weapon has no
                        // ammo. Resolve the icon when both anchors are known.
                        if constexpr (Slot == CHud::Weapon)
                        {
                            const auto [ped, x, y, alpha] = std::tuple{args...};
                            hud.m_nWeaponX = x;
                            hud.m_nWeaponY = y;
                            return;
                        }
                        if constexpr (Slot == CHud::Ammo)
                        {
                            if (hidden[CHud::Weapon])
                                return;
                            if (!hud.DrawWeaponIcon(*game->m_pWorld, args...))
                            {
                                const auto [ped, x, y, alpha] = std::tuple{args...};
                                tHudDraw<CHud::Weapon, Args...>::original(ped, hud.m_nWeaponX, hud.m_nWeaponY, alpha);
                            }
                        }
                        if (selected && hidden[Slot])
                            return;
                    }
                    original(args...);
                }
                static void Install(uintptr_t site, uintptr_t target)
                {
                    original = reinterpret_cast<DrawFn>(OriginalCall(site, target));
                    Branch(site, uintptr_t(&Draw), 0xe8);
                }
            };

            void ApplyGraphics(CGame& game)
            {
                auto& weather = game.m_pWorld->m_Weather;
                const auto& profile = salf::Graphics(weather.m_Story);
                const auto next = profile.Resolve(bool(weather.m_Foreign));
                auto& current = weather.m_Graphics;
                const bool native = profile.Style() == eVisualStyle::SaPC;
                if (weather.m_bUpdated && current == next && weather.m_bNativePreset == native)
                    return;
                SetBuildingDayNight(next.m_Buildings == eVisualStyle::SaPC,
                                    next.m_Timecycle == eTimecycleSource::SA);
                if (current.m_Timecycle != next.m_Timecycle)
                {
                    // The host and Stories share IDs 1 and 2. Discard only their
                    // texture and visibility history, keeping the live SA pool intact.
                    for (auto& corona : CCoronas::Registered())
                        if (corona.id == 1 || corona.id == 2)
                        {
                            corona.texture = nullptr;
                            corona.faded = 0;
                        }
                    *reinterpret_cast<bool*>(sa::addr::SunBlockedByClouds) = false;
                    game.m_SunIntensity = {};
                    CCoronas::HideSun();
                }
                weather.m_bNativePreset = native;
                if (current.m_Vehicles != next.m_Vehicles || current.m_Timecycle != next.m_Timecycle ||
                    current.m_Buildings != next.m_Buildings)
                    CloseVehicleRender();
                if (!next.UsesFrameHistory(weather.m_Story) || !current.UsesFrameHistory(weather.m_Story) ||
                    current.m_Filter != next.m_Filter ||
                    current.m_Buildings != next.m_Buildings || current.m_Timecycle != next.m_Timecycle ||
                    current.m_Vehicles != next.m_Vehicles)
                    game.m_PostEffects.ClearHistory();
                game.m_bPostEffectsFailed = false;
                current = next;
                LogLine("GRAPHICS game=%s style=%s pipeline=%s vehicles=%s timecycle=%s fallback=%d trails=%d "
                        "blur=%d filter=%s correction=%d",
                        weather.m_Story == eStory::LCS ? "LCS" : "VCS", profile.Value(eGraphicsRow::Style),
                        profile.Value(eGraphicsRow::Buildings), profile.Value(eGraphicsRow::Vehicles),
                        profile.Value(eGraphicsRow::Timecycle), profile.Options().m_Timecycle != next.m_Timecycle,
                        next.m_bTrails, next.m_bBlur, profile.Value(eGraphicsRow::Filter), next.m_bCorrection);
            }

            void __cdecl OnSunAndMoon()
            {
                if (probe::nativeReference)
                    return originalSunAndMoon();
                const auto& game = Current();
                if (!booted || (!selected && !lcsSelected) || !game || game->m_bStopped || !game->m_pWorld)
                    return originalSunAndMoon();
                if (!*reinterpret_cast<const bool*>(sa::addr::MenuActive))
                    ApplyGraphics(*game);
                game->m_SunIntensity = {};
                const auto& weather = game->m_pWorld->m_Weather;
                if (weather.m_Graphics.m_Timecycle == eTimecycleSource::SA)
                    return originalSunAndMoon();
                if (!game->m_pWorld->CanSeeOutside() || SkipEffects() || weather.OverridesSky() ||
                    !weather.m_bUpdated || *reinterpret_cast<const float*>(sa::addr::UnderWaterness) >= 1.f)
                {
                    *reinterpret_cast<bool*>(sa::addr::SunBlockedByClouds) = false;
                    return CCoronas::HideSun();
                }

                // SA updates visibility before the lighting callback writes the solar vector.
                const auto hour = *reinterpret_cast<const u8*>(sa::addr::ClockHours) % 24;
                const float f = CWeather::HourFraction();
                // Both games integrate cloud motion from the active weather, independently of the sky colours.
                const float blend = weather.Transition();
                game->m_Clouds.Update(weather.Wind(), *reinterpret_cast<const float*>(sa::addr::CameraHeading),
                                      *reinterpret_cast<const float*>(sa::addr::TimeStep));
                const auto sky = weather.Sky();
                const auto direction = CTimeCycle::SunDirection((hour + f) * 60.f, sky);
                const auto position = CCoronas::CameraPosition() + direction * 150.f;
                const auto time = weather.Sample(hour, f, 0.f, weather.VisualTable(), blend);
                if (sky == eStory::LCS && direction.z > -.2f)
                {
                    // SLUS-21423 0x34FCE0. Keep the visual seed separate from gameplay.
                    auto& seed = game->m_nSunSeed;
                    seed = (seed % 127773) * 16807 - (seed / 127773) * 2836;
                    if (seed < 1)
                        seed += 2147483647;
                    game->m_nSunJitter = u8(seed);
                }
                const auto radii = CCoronas::SunRadii(time, direction.z, sky, game->m_nSunJitter);
                // Null textures keep SA's fade, LOS and cloud checks without drawing an SA disk.
                using RegisterFn = void(__cdecl*)(u32, void*, u8, u8, u8, u8, const CVector&, float, float, void*,
                                                  u8, u8, u8, u8, float, bool, float, bool, float, bool, bool);
                auto add = [&](u32 id, float radius, int colour)
                {
                    if (radius > 0.f)
                        reinterpret_cast<RegisterFn>(sa::addr::RegisterCorona)(
                            id, nullptr, u8(time[colour]), u8(time[colour + 1]), u8(time[colour + 2]), 255,
                            position, radius, 999999.f, nullptr, 0, 0, id == 2, 0, 0.f, false, 0.f, false, 15.f,
                            false, false);
                };
                add(1, radii.core, 21);
                add(2, radii.halo, 24);
            }

            void __cdecl OnRenderCoronas()
            {
                if (probe::nativeReference)
                    return originalRenderCoronas();
                // The native entity pass owns each DFF light's size, colour and far clip.
                auto& game = Current();
                if (booted && game && !game->m_bStopped && game->m_pWorld)
                {
                    game->m_pWorld->m_CutsceneMgr.RenderObjects();
                    game->m_pWorld->RenderCraneCables();
                }
                originalRenderCoronas();
                RenderVehicleStreaks();
                if (booted && selected && game && !game->m_bStopped && game->m_pWorld)
                    game->m_pWorld->m_DollarParticle.Render();
                if (booted && (selected || lcsSelected) && game && !game->m_bStopped && game->m_pWorld &&
                    game->m_pWorld->CanSeeOutside())
                {
                    auto& weather = game->m_pWorld->m_Weather;
                    if (weather.m_Graphics.m_Timecycle != eTimecycleSource::SA && weather.m_bUpdated &&
                        !SkipEffects() && !weather.OverridesSky())
                        CCoronas::RenderSun(weather.m_Current, game->m_SunIntensity, game->m_pSunRaster,
                                            weather.Sky(), game->m_nSunJitter);
                }
            }

            bool RenderPostEffects(CGame& game)
            {
                auto& post = game.m_PostEffects;
                if (!game.m_pWorld || game.m_bStopped || game.m_bPostEffectsFailed ||
                    !game.m_pWorld->m_Weather.m_bUpdated || SkipEffects())
                {
                    post.ClearHistory();
                    return false;
                }
                auto& world = *game.m_pWorld;
                auto* device = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
                auto& row = world.m_Weather.m_Current;
                auto graphics = world.m_Weather.m_Graphics;
                if (graphics.m_Filter == eColourFilter::SaPC)
                {
                    // The native pass already consumed SA's two individually modulated colours.
                    if (!graphics.m_bBlur && !graphics.m_bTrails)
                        return false;
                    graphics.m_Filter = eColourFilter::Off;
                }
                if (!post.Render(device, row, GetTickCount(), world.m_nArea, world.m_CutsceneMgr.m_bPlaying,
                                 world.m_Weather.m_Story, graphics))
                {
                    post.Close();
                    game.m_bPostEffectsFailed = true;
                    game.m_Output << "POSTFX fallback to host until device reset\n" << std::flush;
                    return false;
                }
                if (post.FramesRendered() == 1)
                    game.m_Output << "POSTFX GS light=256 limit=" << row[35] << " intensity=" << row[36]
                                  << " blur=" << row[54] << " offset=" << row[55] << "\n"
                                  << std::flush;
                return true;
            }

            void __cdecl OnColourFilter(u32 first, u32 second)
            {
                if (probe::nativeReference)
                    return originalColourFilter(first, second);
                CaptureVehicleReflection();
                auto& game = Current();
                if (booted && (selected || lcsSelected) && game)
                {
                    if (game->m_pWorld && !game->m_bStopped &&
                        game->m_pWorld->m_Weather.m_Graphics.m_Filter == eColourFilter::SaPC)
                    {
                        originalColourFilter(first, second);
                        game->m_bNativeColourDrawn = true;
                    }
                    game->m_bPostEffectsDrawn = game->m_pWorld && !game->m_pWorld->m_Weather.m_bNativePreset &&
                                               RenderPostEffects(*game);
                    if (game->m_pWorld && game->m_pWorld->m_bSecurityCamera && !game->m_bStopped &&
                        !*reinterpret_cast<const bool*>(sa::addr::MenuActive))
                    {
                        if (!game->m_bPostEffectsDrawn && !game->m_bNativeColourDrawn)
                            originalColourFilter(first, second);
                        auto* device = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
                        if (!CPostEffects::DrawSecurityCamera(
                                device, *reinterpret_cast<const unsigned*>(sa::addr::TimeInMilliseconds)))
                            LogLine("WARNING VCS security camera rendering failed");
                        return;
                    }
                    if (game->m_bPostEffectsDrawn || game->m_bNativeColourDrawn)
                        return;
                }
                originalColourFilter(first, second);
                if (!selected && !lcsSelected && salf::IsSanAndreas() && salf::TrailsEnabled() && !SkipEffects())
                {
                    auto* device = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
                    if (saTrails.RenderTrails(device, GetTickCount(),
                                              *reinterpret_cast<int*>(sa::addr::CurrentArea),
                                              *reinterpret_cast<bool*>(sa::addr::CutsceneRunning)))
                        return;
                }
                saTrails.Close();
            }

            bool HasStoriesColourPass()
            {
                const auto& game = Current();
                return booted && (selected || lcsSelected) && game && game->m_bPostEffectsDrawn;
            }

            void __cdecl OnRadiosity(int limit, int filters, int passes, int intensity)
            {
                if (probe::nativeReference)
                    return originalRadiosity(limit, filters, passes, intensity);
                // Ordinary glow has its own switch, even if SA bypasses the filter
                // or the custom color pass fails. The separate darkness call is native.
                const auto& game = Current();
                if (booted && (selected || lcsSelected) && game && game->m_pWorld && !game->m_bStopped &&
                    game->m_pWorld->m_Weather.m_bUpdated && !game->m_pWorld->m_Weather.m_bNativePreset &&
                    !SkipEffects() && (!game->m_pWorld->m_Weather.m_Graphics.m_bTrails || game->m_bPostEffectsDrawn))
                    return;
                originalRadiosity(limit, filters, passes, intensity);
            }

            // SA captured its front buffer before OnColourFilter. Its underwater distortion
            // would draw that old image over the Stories output at the immersion threshold.
            void __cdecl OnHeatHaze(float intensity, bool alphaMask)
            {
                if (HasStoriesColourPass() &&
                    *reinterpret_cast<const float*>(sa::addr::UnderWaterness) >=
                        *reinterpret_cast<const float*>(sa::addr::WaterFXStartUnderWaterness))
                    return;
                originalHeatHaze(intensity, alphaMask);
            }

            void __cdecl OnUnderWaterRipple(u32 colour, float x, float y, float strength, float speed,
                                            float frequency)
            {
                if (!HasStoriesColourPass())
                    originalRipple(colour, x, y, strength, speed, frequency);
            }

            void __cdecl OnReleaseRasters()
            {
                saTrails.Close();
                CloseVehicleRender();
                CloseBuildingRender();
                if (auto& game = Current())
                {
                    game->m_PostEffects.Close();
                    game->m_bNativeColourDrawn = game->m_bPostEffectsFailed = game->m_bPostEffectsDrawn = false;
                }
                originalReleaseRasters();
            }
        } // namespace

        void InstallPostEffects()
        {
            using namespace sa::addr;
            originalPhotograph = reinterpret_cast<PhotographFn>(OriginalCall(TakePhotographCall, TakePhotograph));
            Branch(TakePhotographCall, uintptr_t(&OnTakePhotograph), 0xE8);
            originalBulletSight =
                reinterpret_cast<BulletSightFn>(OriginalCall(BulletSightCall, ProcessLineOfSight));
            Branch(BulletSightCall, uintptr_t(&OnBulletSight), 0xE8);
            sa::tPickup::InstallWeaponDrops();
            CHud::InstallMissionTimers();
            for (auto site : TutorialHelpCalls)
            {
                if (DirectsTo(site, SetHelpMessage))
                    Branch(site, uintptr_t(&NativeTutorial), 0xE8);
                else
                    LogLine("HUD tutorial call modified at %08X, leaving it untouched", unsigned(site));
            }
            tHudDraw<CHud::Weapon, void*, int, int, float>::Install(DrawWeaponCall, DrawWeaponIcon);
            tHudDraw<CHud::Ammo, void*, int, int, float>::Install(DrawPlayerAmmoCall, DrawAmmo);
            tHudDraw<CHud::Clock, float, float, const char*>::Install(DrawClockCall, PrintString);
            tHudDraw<CHud::Money, float, float, const char*>::Install(DrawMoneyCall, PrintString);
            tHudDraw<CHud::Armour, int, int, int>::Install(DrawArmourCall, RenderArmourBar);
            tHudDraw<CHud::Health, int, int, int>::Install(DrawHealthCall, RenderHealthBar);
            // CHud::RenderHealthBar resolves the actual height after HUD scaling.
            originalHealthChart = reinterpret_cast<BarFn>(OriginalCall(0x589395, DrawBarChart));
            Branch(0x589395, uintptr_t(&HealthChart), 0xe8);
            tHudDraw<CHud::Wanted>::Install(DrawWantedCall, DrawWanted);
            tHudDraw<CHud::VehicleName>::Install(DrawVehicleNameCall, DrawVehicleName);
            originalPlaceName = reinterpret_cast<decltype(originalPlaceName)>(
                OriginalCall(ProcessPlaceNameCall, ProcessPlaceName));
            Branch(ProcessPlaceNameCall, uintptr_t(&OnPlaceName), 0xE8);
            originalSunAndMoon =
                reinterpret_cast<decltype(originalSunAndMoon)>(OriginalCall(DoSunAndMoonCall, DoSunAndMoon));
            Branch(DoSunAndMoonCall, uintptr_t(&OnSunAndMoon), 0xE8);
            originalRenderClouds =
                reinterpret_cast<decltype(originalRenderClouds)>(OriginalCall(RenderCloudsCall, RenderClouds));
            Branch(RenderCloudsCall, uintptr_t(&OnRenderClouds), 0xE8);
            originalUpdateCorona = reinterpret_cast<UpdateCoronaFn>(OriginalCall(UpdateCoronaCall, UpdateCorona));
            Branch(UpdateCoronaCall, uintptr_t(&OnUpdateCorona), 0xE8);
            originalRenderCoronas =
                reinterpret_cast<decltype(originalRenderCoronas)>(OriginalCall(RenderCoronasCall, RenderCoronas));
            Branch(RenderCoronasCall, uintptr_t(&OnRenderCoronas), 0xE8);
            originalColourFilter = reinterpret_cast<ColourFilterFn>(OriginalCall(ColourFilterCall, ColourFilter));
            originalRadiosity = reinterpret_cast<RadiosityFn>(OriginalCall(RadiosityCall, Radiosity));
            originalHeatHaze = reinterpret_cast<HeatHazeFn>(OriginalCall(HeatHazeCall, HeatHaze));
            originalRipple = reinterpret_cast<RippleFn>(OriginalCall(UnderWaterRippleCall, UnderWaterRipple));
            originalReleaseRasters =
                reinterpret_cast<ReleaseRastersFn>(OriginalCall(ReleaseRastersCall, ReleaseRasters));
            Branch(ColourFilterCall, uintptr_t(&OnColourFilter), 0xE8);
            // Leave the separate darkness-filter radiosity call alone.
            Branch(RadiosityCall, uintptr_t(&OnRadiosity), 0xE8);
            Branch(HeatHazeCall, uintptr_t(&OnHeatHaze), 0xE8);
            Branch(UnderWaterRippleCall, uintptr_t(&OnUnderWaterRipple), 0xE8);
            Branch(ReleaseRastersCall, uintptr_t(&OnReleaseRasters), 0xE8);
        }
    } // namespace host

    extern "C" void VcsLighting(bool after)
    {
        auto& s = Current();
        if (s && !after)
        {
            if (!s->m_bPostEffectsDrawn)
                s->m_PostEffects.ClearHistory();
            s->m_bNativeColourDrawn = s->m_bPostEffectsDrawn = false;
        }
        if (!s || !s->m_pWorld || s->m_bStopped || *reinterpret_cast<const bool*>(sa::addr::MenuActive))
            return;
        auto& b = *s->m_pWorld;
        if (!after)
            host::ApplyGraphics(*s);
        try
        {
            if (after)
                b.m_Weather.Directional();
            else
                b.m_Weather.Apply(b.m_ScriptEngine, s->m_Output);
        }
        catch (const std::exception& e)
        {
            s->m_Output << "HALT climate " << e.what() << "\n" << std::flush;
            s->m_bStopped = true;
        }
    }
    extern "C" void VcsSessionEnd(bool reuseWorld)
    {
        debug::CDebugLog::Enable(false);
        host::saTrails.Close();
        host::CloseVehicleRender(!reuseWorld);
        host::CloseBuildingRender();
        host::SetBuildingDayNight(false);
        swimTest = false;
        testForkAxis = testReverse = 0;
        auto& s = Current();
        if (!s)
            return;
        s->m_View.m_Trainer.Shutdown();
        if (s->m_pWorld)
        {
            auto& b = *s->m_pWorld;
            host::CTxdStore::DiscardQueuedShadows();
            if (reuseWorld)
            {
                for (int i = 0; i < 30; ++i)
                    b.m_Buildings.RemoveEmpireModel(b, i);
                b.m_Winch.Clear(b);
                b.m_FerrisWheel.Remove(b);
                b.m_Objects.RestoreScenery();
                b.RestoreShells();
            }
            b.m_Radio.Stop();
        }
        s.reset();
    }
    extern "C" bool VcsPauseDisabled()
    {
        auto& game = Current();
        return game && game->m_pWorld && game->m_pWorld->m_bPauseDisabled;
    }

    extern "C" void VcsTick(unsigned ms)
    {
        auto& game = GetGame();
        game.Process(ms);
        if (game.m_bStopped && !game.m_View.m_Assertion.empty())
            game.m_View.InspectFailure();
    }
    extern "C" void VcsUpdateCutscene()
    {
        auto& s = Current();
        if (!s || !s->m_pWorld || s->m_bStopped || *reinterpret_cast<const bool*>(sa::addr::MenuActive))
            return;
        try
        {
            s->UpdateCutscene();
        }
        catch (const std::exception& e)
        {
            s->m_Output << "HALT cutscene " << e.what() << "\n" << std::flush;
            s->m_bStopped = true;
            s->m_View.m_Error = e.what();
            s->m_View.m_bConsole = true;
        }
    }
    extern "C" void VcsEntrances()
    {
        auto& s = GetGame();
        if (!s.m_pWorld || s.m_bStopped)
            return;
        auto& b = *s.m_pWorld;
        // Resubmit the last script frame before each SA C3dMarkers update.
        const auto& cylinders = b.m_Markers.Collect(b.m_nArea);
        if (!b.m_bHandedOff || b.m_CutsceneMgr.m_bPlaying)
            return;
        if (!b.m_bHudHidden)
        {
            using PlaceSet =
                void(__cdecl*)(u32, uint16_t, CVector&, float, u8, u8, u8, u8, uint16_t, float, int16_t);
            constexpr uint16_t cylinder = 1;
            using Arrow = void(__cdecl*)(CVector, float, int, int, int, int, float, float, float);
            if (const auto& target = b.m_Markers.m_NavigationTarget)
            {
                // SLUS-21423 0x151898 places the navigation pointer in front
                // of the camera. It is separate from arrows over checkpoints.
                const auto offset = *reinterpret_cast<const u8*>(sa::addr::ActiveCam) * sa::addr::CamSize;
                const auto front = *reinterpret_cast<const CVector*>(sa::addr::CamFront + offset);
                auto pos = *reinterpret_cast<const CVector*>(sa::addr::CamSource + offset) + front * 3.f;
                pos.z += .8f;
                const auto delta = pos - *target;
                const float length = delta.GetLength();
                if (length > .001f)
                {
                    const auto dir = delta * (1.f / length);
                    reinterpret_cast<Arrow>(sa::addr::DirectionArrowSet)(pos, .8f, 0, 139, 64, 200,
                                                                         dir.x, dir.y, dir.z);
                }
            }
            for (const auto& marker : cylinders)
            {
                auto pos = marker.position;
                if (pos.z <= -1000.f)
                {
                    bool found = false;
                    pos.z = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, void**)>(
                        sa::addr::FindGroundZFor3DCoord)(pos.x, pos.y, 1000.f, &found, nullptr);
                    if (!found)
                        continue;
                }
                using Place = void*(__cdecl*)(u32, uint16_t, CVector&, float, u8, u8, u8, u8, uint16_t,
                                              float, int16_t, CVector, bool);
                if (marker.ring)
                {
                    constexpr uint16_t torus = 4;
                    const auto& c = marker.colour;
                    reinterpret_cast<Place>(sa::addr::PlaceMarker)(marker.id, torus, pos, marker.radius, c[0],
                                                                   c[1], c[2], 100, 1, 1.f, 0, marker.direction,
                                                                   false);
                    continue;
                }
                if (marker.checkpoint)
                {
                    const auto& c = marker.colour;
                    // PlaceMarkerSet forces rotation, even for a stationary tube.
                    // Keep the LCS cylinder transform stable across render frames.
                    if (s.m_pWorld->IsLcs())
                        reinterpret_cast<Place>(sa::addr::PlaceMarker)(marker.id, 2, pos, marker.radius, c[0],
                                                                      c[1], c[2], 85, 128, 0.f, 0, {}, false);
                    else
                        reinterpret_cast<PlaceSet>(sa::addr::PlaceMarkerSet)(marker.id, 2, pos, marker.radius, c[0],
                                                                             c[1], c[2], 255, 128, 0.f, 1);
                    if (marker.direction.GetLength() > 0.f)
                    {
                        const auto& rgb = marker.arrowColour;
                        const auto& dir = marker.direction;
                        pos.z += marker.arrowHeight;
                        reinterpret_cast<Arrow>(sa::addr::DirectionArrowSet)(pos, 3.2f, rgb[0], rgb[1], rgb[2],
                                                                             200, -dir.x, -dir.y, -dir.z);
                    }
                    continue;
                }
                // Match scm::CTheScripts::DrawScriptSpheres, including native pulse and ground alignment.
                reinterpret_cast<PlaceSet>(sa::addr::PlaceMarkerSet)(marker.id, cylinder, pos, marker.radius, 255,
                                                                     0, 0, 228, 2048, .1f, 0);
            }
        }
        if (s.m_bTestWorld)
        {
            if (s.m_nDoorIndex < b.m_EntryExitMgr.m_Gates.size() && (s.m_nDoorStep >= 3 && s.m_nDoorStep <= 6))
                s.m_bMarkerSeen |= b.m_EntryExitMgr.DrawEntrances(&b.m_EntryExitMgr.m_Gates[s.m_nDoorIndex]);
        }
        else if (!*reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled))
            b.m_EntryExitMgr.DrawEntrances();
    }
    extern "C" void VcsKey(unsigned k)
    {
        GetGame().ProcessKey(k);
    }
    extern "C" bool VcsInput(unsigned m, unsigned k)
    {
        if (!debug::CDebugMenu::Enabled())
            return false;
        auto& v = GetGame().m_View;
        if (!v.m_bConsole && !v.m_bQuick)
            return (m == WM_KEYDOWN || m == WM_KEYUP) && v.m_Feed.HasHistory() && (k == VK_PRIOR || k == VK_NEXT);
        if (m == WM_KILLFOCUS || *reinterpret_cast<bool*>(sa::addr::MenuActive))
        {
            if (v.m_bQuick)
                v.CloseQuick();
            return false;
        }
        if (!m)
        {
            v.Mouse();
            // Do not pass a held click through to the weapon after T opens F10.
            if (v.m_bQuick || v.m_bLockText || v.m_bLmb || v.m_bRmb)
                std::memset(reinterpret_cast<void*>(sa::addr::PadState), 0, 48);
            return v.m_bQuick || v.m_bLockText;
        }
        // The key-up often arrives after the one-line editor has closed.
        // Never leave Enter or Escape down in the shared ImGui context.
        if (v.m_bQuick && (m == WM_KEYDOWN || m == WM_KEYUP) && (k == VK_RETURN || k == VK_ESCAPE))
        {
            if (m == WM_KEYDOWN)
            {
                v.m_bCancel = k == VK_ESCAPE;
                v.m_bSubmit = k == VK_RETURN;
            }
            return true;
        }
        // TranslateMessage sends WM_CHAR even when the opening key was consumed.
        if (v.m_bIgnoreT)
        {
            if (m == WM_CHAR && (k == 't' || k == 'T'))
                return true;
            if (m == WM_KEYUP && k == 'T')
                v.m_bIgnoreT = false;
        }
        if (m != WM_MOUSEWHEEL && v.m_Events.size() < 256)
            v.m_Events.push_back({k, m != WM_KEYUP, m == WM_CHAR});
        return true;
    }
    extern "C" void VcsDraw(IDirect3DDevice9* d)
    {
        // ShowRaster also runs for native titles and while changing worlds.
        host::crash::Snapshot();
        if (!host::booted || !Current())
            return debug::CDebugMenu::DrawFrame(d, nullptr);
        auto& s = *Current();
        if (!s.m_bStopped && s.m_pWorld && s.m_pWorld->m_Weather.m_bUpdated &&
            s.m_pWorld->m_Weather.m_Graphics.m_bCorrection &&
            !*reinterpret_cast<const bool*>(sa::addr::MenuActive))
        {
            const bool graded = s.m_PostEffects.GradeDisplay(d);
            if (s.m_PostEffects.FramesRendered() == 1)
                host::LogLine("DISPLAY Stories YCbCrCorrection applied=%d", graded);
        }
        debug::CDebugMenu::DrawFrame(d, &s.m_View);
    }

    // Draw Stories script text at the host HUD draw site.
    extern "C" void VcsStation()
    {
        auto& s = GetGame();
        if (!s.m_pWorld || *reinterpret_cast<bool*>(sa::addr::MenuActive))
            return;
        if (s.m_bStopped || s.m_pWorld->m_CutsceneMgr.m_bPlaying)
            return;
        auto& hud = s.m_pWorld->m_Hud;
        if (s.m_pWorld->IsVcs())
            hud.DrawBinoculars();
        hud.DrawCredits();
        if (s.m_pWorld->IsVcs())
            hud.m_Empire.Draw(s.m_pWorld->m_bHudHidden, s.m_pWorld->m_CutsceneMgr.m_PermanentHelp);
        if (!s.m_pWorld->m_bHudHidden)
        {
            if (s.m_pWorld->IsVcs())
                s.m_pWorld->m_Hud.DrawPager();
            s.m_pWorld->m_Hud.DrawScriptText(*s.m_pWorld);
        }
    }

} // namespace stories
