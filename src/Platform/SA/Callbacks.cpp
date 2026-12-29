#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/VehicleRender.h"
#include "Platform/SA/BuildingRender.h"
#include "Platform/SALF/Settings.h"
#include "Renderer/Coronas.h"
#include "Core/Game.h"
namespace stories
{
    bool swimTest = false;
    short testForkAxis = 0;
    extern "C" void VcsMissionPad()
    {
        if (const auto& game = Current(); game && game->m_bTestMission)
            game->ApplyCampaignPad();
        if ((!swimTest && !testForkAxis) || *reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled) ||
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

            struct tRegisteredCorona
            {
                CVector position;
                u32 id;
                u8 fields[32];
                u8 faded;
                u8 flags[11];
            };
            static_assert(sizeof(tRegisteredCorona) == 0x3C && offsetof(tRegisteredCorona, id) == 0xC &&
                          offsetof(tRegisteredCorona, faded) == 0x30);
            using UpdateCoronaFn = void(__thiscall*)(tRegisteredCorona*);
            UpdateCoronaFn originalUpdateCorona;

            // SALF may relocate or enlarge the pool. Sample the actual entry updated by SA.
            void __fastcall OnUpdateCorona(tRegisteredCorona* corona, void*)
            {
                originalUpdateCorona(corona);
                if ((corona->id != 1 && corona->id != 2) || !booted || !selected)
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
                auto& game = Current();
                if (!booted || !selected || !game || game->m_bStopped || !game->m_pWorld ||
                    game->m_pWorld->m_nArea != 0 || SkipEffects() ||
                    *reinterpret_cast<const float*>(sa::addr::UnderWaterness) >= 1.f)
                    return originalRenderClouds();
                const auto& weather = game->m_pWorld->m_Weather;
                const auto& clouds = game->m_Clouds;
                if (!weather.m_bUpdated ||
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
                                        CWeather::HourFraction()));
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
                if (!hit || !booted || !selected || !game || game->m_bStopped || !game->m_pWorld ||
                    !game->m_pWorld->m_bStopRifleBulletsAtBuildings || !entity || !*entity ||
                    ((*entity)[sa::addr::EntityTypeOffset] & 7) != 1)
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
                        bullet.exists = false;
                        break;
                    }
                }
                return hit;
            }

            template <CHud::eComponent Slot, typename... Args> struct tHudDraw
            {
                using DrawFn = void(__cdecl*)(Args...);
                static inline DrawFn original;
                static void __cdecl Draw(Args... args)
                {
                    const auto& game = Current();
                    if (booted && selected && game && !game->m_bStopped && game->m_pWorld)
                    {
                        const auto& hidden = game->m_pWorld->m_Hud.m_HiddenBy;
                        if (hidden[Slot] || (Slot == CHud::Ammo && hidden[CHud::Weapon]))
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

            void __cdecl OnSunAndMoon()
            {
                const auto& game = Current();
                if (!booted || !selected || !game || game->m_bStopped || !game->m_pWorld)
                    return originalSunAndMoon();
                game->m_SunIntensity = {};
                const auto& weather = game->m_pWorld->m_Weather;
                if (game->m_pWorld->m_nArea != 0 || SkipEffects() || weather.m_fExtraBlend > 0.f ||
                    !weather.m_bUpdated || *reinterpret_cast<const float*>(sa::addr::UnderWaterness) >= 1.f)
                {
                    *reinterpret_cast<bool*>(sa::addr::SunBlockedByClouds) = false;
                    return CCoronas::HideSun();
                }

                // SA updates visibility before the lighting callback writes the VCS sun vector.
                const auto hour = *reinterpret_cast<const u8*>(sa::addr::ClockHours) % 24;
                const float f = CWeather::HourFraction();
                // The SA weather update may already have replaced the previous VCS wind.
                const float wind =
                    std::lerp(weather.m_aWind[weather.m_State.old], weather.m_aWind[weather.m_State.next], f);
                game->m_Clouds.Update(wind, *reinterpret_cast<const float*>(sa::addr::CameraHeading),
                                      *reinterpret_cast<const float*>(sa::addr::TimeStep));
                const auto direction = CTimeCycle::SunDirection((hour + f) * 60.f);
                const auto position = CCoronas::CameraPosition() + direction * 150.f;
                const auto time = weather.Sample(hour, f);
                const auto radii = CCoronas::SunRadii(time, direction.z);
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
                // The native entity pass owns each DFF light's size, colour and far clip.
                auto& game = Current();
                if (booted && game && !game->m_bStopped && game->m_pWorld)
                {
                    if (!game->m_pWorld->m_nArea)
                        game->m_pWorld->m_Ferry.Render();
                    game->m_pWorld->m_CutsceneMgr.RenderObjects();
                }
                originalRenderCoronas();
                if (booted && selected && game && !game->m_bStopped && game->m_pWorld)
                    game->m_pWorld->m_DollarParticle.Render();
                if (booted && selected && game && !game->m_bStopped && game->m_pWorld &&
                    game->m_pWorld->m_nArea == 0)
                {
                    auto& weather = game->m_pWorld->m_Weather;
                    if (weather.m_bUpdated && !SkipEffects() && weather.m_fExtraBlend <= 0.f)
                        CCoronas::RenderSun(weather.m_Current, game->m_SunIntensity, game->m_pSunRaster);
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
                if (!post.Render(device, row, GetTickCount(), world.m_nArea, world.m_CutsceneMgr.m_bPlaying,
                                 salf::TrailsEnabled()))
                {
                    post.Close();
                    game.m_bPostEffectsFailed = true;
                    game.m_Output << "POSTFX fallback to host until device reset\n" << std::flush;
                    return false;
                }
                if (post.FramesRendered() == 1)
                    game.m_Output << "POSTFX GS light=256 colour=512 limit=" << row[35] << " intensity=" << row[36]
                                  << " blur=" << row[54] << " offset=" << row[55] << "\n"
                                  << std::flush;
                return true;
            }

            void __cdecl OnColourFilter(u32 first, u32 second)
            {
                CaptureVehicleReflection();
                auto& game = Current();
                if (booted && selected && game)
                {
                    game->m_bPostEffectsDrawn = RenderPostEffects(*game);
                    if (game->m_pWorld && game->m_pWorld->m_bSecurityCamera && !game->m_bStopped &&
                        !*reinterpret_cast<const bool*>(sa::addr::MenuActive))
                    {
                        if (!game->m_bPostEffectsDrawn)
                            originalColourFilter(first, second);
                        auto* device = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
                        if (!CPostEffects::DrawSecurityCamera(
                                device, *reinterpret_cast<const unsigned*>(sa::addr::TimeInMilliseconds)))
                            LogLine("WARNING VCS security camera rendering failed");
                        return;
                    }
                    if (game->m_bPostEffectsDrawn)
                        return;
                }
                originalColourFilter(first, second);
                if (!selected && salf::IsSanAndreas() && salf::TrailsEnabled() && !SkipEffects())
                {
                    auto* device = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
                    if (saTrails.RenderTrails(device, GetTickCount(),
                                              *reinterpret_cast<int*>(sa::addr::CurrentArea),
                                              *reinterpret_cast<bool*>(sa::addr::CutsceneRunning)))
                        return;
                }
                saTrails.Close();
            }

            bool HasVcsColourPass()
            {
                const auto& game = Current();
                return booted && selected && game && game->m_bPostEffectsDrawn;
            }

            void __cdecl OnRadiosity(int limit, int filters, int passes, int intensity)
            {
                if (!HasVcsColourPass())
                    originalRadiosity(limit, filters, passes, intensity);
            }

            // SA captured its front buffer before OnColourFilter. Its underwater distortion
            // would draw that old image over the VCS output at the immersion threshold.
            void __cdecl OnHeatHaze(float intensity, bool alphaMask)
            {
                if (HasVcsColourPass() &&
                    *reinterpret_cast<const float*>(sa::addr::UnderWaterness) >=
                        *reinterpret_cast<const float*>(sa::addr::WaterFXStartUnderWaterness))
                    return;
                originalHeatHaze(intensity, alphaMask);
            }

            void __cdecl OnUnderWaterRipple(u32 colour, float x, float y, float strength, float speed,
                                            float frequency)
            {
                if (!HasVcsColourPass())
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
                    game->m_bPostEffectsFailed = game->m_bPostEffectsDrawn = false;
                }
                originalReleaseRasters();
            }
        } // namespace

        void InstallPostEffects()
        {
            using namespace sa::addr;
            originalBulletSight =
                reinterpret_cast<BulletSightFn>(OriginalCall(BulletSightCall, ProcessLineOfSight));
            Branch(BulletSightCall, uintptr_t(&OnBulletSight), 0xE8);
            tHudDraw<CHud::Weapon, void*, int, int, float>::Install(DrawWeaponCall, DrawWeaponIcon);
            tHudDraw<CHud::Ammo, void*, int, int, float>::Install(DrawPlayerAmmoCall, DrawAmmo);
            tHudDraw<CHud::Clock, float, float, const char*>::Install(DrawClockCall, PrintString);
            tHudDraw<CHud::Money, float, float, const char*>::Install(DrawMoneyCall, PrintString);
            tHudDraw<CHud::Armour, int, int, int>::Install(DrawArmourCall, RenderArmourBar);
            tHudDraw<CHud::Health, int, int, int>::Install(DrawHealthCall, RenderHealthBar);
            tHudDraw<CHud::Wanted>::Install(DrawWantedCall, DrawWanted);
            tHudDraw<CHud::VehicleName>::Install(DrawVehicleNameCall, DrawVehicleName);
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
            s->m_bPostEffectsDrawn = false;
        }
        if (!s || !s->m_pWorld || s->m_bStopped || *reinterpret_cast<const bool*>(sa::addr::MenuActive))
            return;
        auto& b = *s->m_pWorld;
        if (!b.IsVcs())
        {
            if (!after && b.m_Weather.m_bExtraOn && b.m_Weather.m_ExtraLight)
            {
                const auto index = *reinterpret_cast<const u32*>(sa::addr::CurrentStoredValue) & 15u;
                reinterpret_cast<CVector*>(sa::addr::VectorToSun)[index] = *b.m_Weather.m_ExtraLight;
            }
            return;
        }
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
        host::CloseVehicleRender();
        host::CloseBuildingRender();
        swimTest = false;
        testForkAxis = 0;
        auto& s = Current();
        if (!s)
            return;
        if (s->m_pWorld)
        {
            auto& b = *s->m_pWorld;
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
        auto& v = s->m_View;
        if (v.m_pCtx)
        {
            auto prev = ImGui::GetCurrentContext();
            ImGui::SetCurrentContext(v.m_pCtx);
            v.m_Ui.reset();
            if (v.m_bReady)
                ImGui_ImplDX9_Shutdown();
            ImGui::DestroyContext(v.m_pCtx);
            ImGui::SetCurrentContext(prev == v.m_pCtx ? nullptr : prev);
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
        // Consume the preceding MPACK tick before SA updates C3dMarkers. A
        // script highlight lasts one tick, including when a fade hides it.
        const auto& cylinders = b.m_Markers.Collect(b.m_nArea);
        if (!b.m_bHandedOff || b.m_CutsceneMgr.m_bPlaying)
            return;
        if (!b.m_bHudHidden)
        {
            using PlaceSet =
                void(__cdecl*)(u32, uint16_t, CVector&, float, u8, u8, u8, u8, uint16_t, float, int16_t);
            constexpr uint16_t cylinder = 1;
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
                if (marker.checkpoint)
                {
                    const auto& c = marker.colour;
                    reinterpret_cast<PlaceSet>(sa::addr::PlaceMarkerSet)(marker.id, 2, pos, marker.radius, c[0],
                                                                         c[1], c[2], 255, 128, 0.f, 1);
                    if (marker.direction.GetLength() > 0.f)
                    {
                        using Arrow = void(__cdecl*)(CVector, float, int, int, int, int, float, float, float);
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
            if (v.m_bQuick || v.m_bLockText)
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
        if (!host::booted || (!host::selected && !host::lcsSelected) || !Current())
            return;
        auto& s = *Current();
        if (salf::YCbCrCorrectionEnabled() && !s.m_bStopped && s.m_pWorld && s.m_pWorld->m_Weather.m_bUpdated &&
            !*reinterpret_cast<const bool*>(sa::addr::MenuActive))
        {
            const bool graded = s.m_PostEffects.GradeDisplay(d);
            if (s.m_PostEffects.FramesRendered() == 1)
                host::LogLine("DISPLAY VCS YCbCrCorrection applied=%d", graded);
        }
        s.m_View.Draw(d);
    }

    // Replace just the radio label at SA's own HUD draw site. Match CFont settings.
    extern "C" void VcsStation()
    {
        auto& s = GetGame();
        if (!s.m_pWorld || *reinterpret_cast<bool*>(sa::addr::MenuActive))
            return;
        if (!s.m_bStopped && !s.m_pWorld->m_CutsceneMgr.m_bPlaying)
        {
            s.m_pWorld->m_Hud.DrawBinoculars();
            s.m_pWorld->m_Hud.DrawCredits();
            s.m_pWorld->m_Hud.m_Empire.Draw(s.m_pWorld->m_bHudHidden, s.m_pWorld->m_CutsceneMgr.m_PermanentHelp);
        }
        if (!s.m_bStopped && !s.m_pWorld->m_bHudHidden && !s.m_pWorld->m_CutsceneMgr.m_bPlaying)
        {
            s.m_pWorld->m_Hud.DrawPager();
            s.m_pWorld->m_Hud.DrawScriptText(*s.m_pWorld);
        }
        else
            s.m_pWorld->m_DisplayText.clear();
        auto text = s.m_pWorld->m_Radio.Notice();
        if (!text)
            return;
        float w = float(*reinterpret_cast<int*>(sa::addr::ScreenWidth)),
              h = float(*reinterpret_cast<int*>(sa::addr::ScreenHeight));
        auto flag = [](uintptr_t fn, int n) { reinterpret_cast<void(__cdecl*)(int)>(fn)(n); };
        flag(sa::addr::SetFontStyle, 2);
        flag(sa::addr::SetJustify, 0);
        reinterpret_cast<void(__cdecl*)(int, int)>(sa::addr::SetBackground)(0, 0);
        reinterpret_cast<void(__cdecl*)(float, float)>(sa::addr::SetFontScale)(w / 640 * .6f, h / 448 * .9f);
        flag(sa::addr::SetProportional, 1);
        flag(sa::addr::SetOrientation, 0);
        flag(sa::addr::SetRightJustifyWrap, 0);
        flag(sa::addr::SetEdge, 1);
        flag(sa::addr::SetDropColor, 0xff000000);
        flag(sa::addr::SetFontColor, 0xff53cfef);
        reinterpret_cast<void(__cdecl*)(float, float, const char*)>(sa::addr::PrintString)(w / 2, h * 22 / 448,
                                                                                           text);
        reinterpret_cast<void(__cdecl*)()>(sa::addr::DrawFonts)();
    }

} // namespace stories
