#pragma once
#include <cstdint>
// SALF 1.0.0 module-relative offsets for settings and the native save page.
namespace stories::salf::offset
{
    // Native lane spacing and median scale referenced by the SA car controllers.
    inline constexpr std::uintptr_t LaneWidth = 0x2BF58C, LaneWidthFactor = 0x32DD78;
    // SALF 1.0.0 mission-pack confirmation and restart dispatcher.
    inline constexpr std::uintptr_t GetTitleManagerCall = 0x179158;
    inline constexpr std::uintptr_t GetTitleManager = 0x70580;
    inline constexpr std::uintptr_t RequestNewGameCall = 0x17916A;
    inline constexpr std::uintptr_t RequestNewGame = 0x710B0;
    inline constexpr std::uintptr_t ReadWorldReload = 0x162E5A;
    inline constexpr std::uintptr_t ReloadWorld = 0xA6;
    inline constexpr std::uintptr_t CurrentTitle = 0x32DF54;
    // SALF 1.0.0 CHostTextureDetail per-atomic pass, shared by both primitive types.
    inline constexpr std::uintptr_t DetailPrimitive = 0x3FB20, DetailIndexed = 0x3FB70;
    inline constexpr std::uintptr_t DetailActive = 0x1647F28;
    inline constexpr std::uintptr_t GetTrails = 0x4D570;
    inline constexpr std::uintptr_t GetConfig = 0x29AC0;
    inline constexpr std::uintptr_t SaveConfigCleanupCall = 0x2AAB0;
    inline constexpr std::uintptr_t ConfigCleanup = 0x27F30;
    inline constexpr std::uintptr_t SettingsCategory = 0x32DF58;
    inline constexpr std::uintptr_t SettingsSelection = 0x5C1B1A4;
    inline constexpr std::uintptr_t OpenSettings = 0x1A9130;
    inline constexpr std::uintptr_t SettingsInput = 0x1A9440;
    inline constexpr std::uintptr_t BuildSettings = 0x1A8D50;
    inline constexpr std::uintptr_t DrawSettingsRowsCall = 0x1A9038;
    inline constexpr std::uintptr_t InputSettingsRowsCall = 0x1A94D1;
    inline constexpr std::uintptr_t SettingsHelpCall = 0x1A9044;
    inline constexpr std::uintptr_t SettingsHelp = 0x1A91C0;
    inline constexpr std::uintptr_t CycleSettingCall = 0x1A9580;
    inline constexpr std::uintptr_t CycleSetting = 0x4D670;
    inline constexpr std::uintptr_t SettingValueCall = 0x1A8E69;
    inline constexpr std::uintptr_t SettingValue = 0x4D740;
    inline constexpr std::uintptr_t DrawSelectorCall = 0x1A89A4;
    inline constexpr std::uintptr_t DrawSelector = 0x15BDE0;
    inline constexpr std::uintptr_t TitleWidth = 0x1E1E60;
    inline constexpr std::uintptr_t MenuPage = 0xCBEF0;
    inline constexpr std::uintptr_t PreparePage = 0x1A8BC0;
    inline constexpr std::uintptr_t SelectedRow = 0x5C1B184;
    inline constexpr std::uintptr_t MenuPageCall = 0x1A87CB;
    inline constexpr std::uintptr_t PreparePageCall = 0x1A87A8;
    inline constexpr std::uintptr_t TitleWidthCall = 0x15BEA4;
    inline constexpr std::uintptr_t SetTitleCall = 0x1A8B39;
    inline constexpr std::uintptr_t SetTitle = 0x1ABAF0;
    inline constexpr std::uintptr_t RefreshSlotsCall = 0x1A8B41;
    inline constexpr std::uintptr_t RefreshSlots = 0x1AB2E0;
    inline constexpr std::uintptr_t TitleTextCall = 0x1A897D;
    inline constexpr std::uintptr_t TitleText = 0x4ED00;
    inline constexpr std::uintptr_t PromptCall = 0x1A88AF;
    inline constexpr std::uintptr_t LookupPrompt = 0x1E1420;
    inline constexpr std::uintptr_t SlotStates = 0x5C1B1B4;
    inline constexpr std::uintptr_t SaveNames = 0x5C1B1E8;
    inline constexpr std::uintptr_t SaveDates = 0x5C1BF20;
} // namespace stories::salf::offset
