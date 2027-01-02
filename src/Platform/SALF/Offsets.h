#pragma once
#include <cstdint>
// Select the layout only after verifying the loaded SALF build in RequireSalf.
namespace stories::salf::offset
{
    inline bool use110 = false;

    struct tOffset
    {
        std::uintptr_t m_100, m_110;

        operator std::uintptr_t() const noexcept
        {
            return use110 ? m_110 : m_100;
        }
    };

    // Native lane spacing and median scale referenced by the SA car controllers.
    inline constexpr tOffset LaneWidth{0x2BF58C, 0x2D6F04};
    inline constexpr tOffset LaneWidthFactor{0x32DD78, 0x3456F0};
    // SALF mission-pack confirmation and restart dispatcher.
    inline constexpr tOffset GetTitleManagerCall{0x179158, 0x185368};
    inline constexpr tOffset GetTitleManager{0x70580, 0x63800};
    inline constexpr tOffset RequestNewGameCall{0x17916A, 0x18537A};
    inline constexpr tOffset RequestNewGame{0x710B0, 0x64360};
    inline constexpr tOffset ReadWorldReload{0x162E5A, 0x16CA07};
    inline constexpr tOffset ReloadWorld{0xA6, 0xBE};
    inline constexpr tOffset CurrentTitle{0x32DF54, 0x3458DC};
    // SALF 1.1.0 wraps the HUD draw jump as well as the menu call.
    inline constexpr std::uintptr_t HudBlips110 = 0x19AD80;
    // SALF CHostTextureDetail per-atomic pass, shared by both primitive types.
    inline constexpr tOffset DetailPrimitive{0x3FB20, 0x3E080};
    inline constexpr tOffset DetailIndexed{0x3FB70, 0x3E0D0};
    inline constexpr tOffset DetailActive{0x1647F28, 0x165F2CC};
    inline constexpr tOffset GetTrails{0x4D570, 0x4C5F0};
    inline constexpr tOffset GetConfig{0x29AC0, 0x245E0};
    inline constexpr tOffset SaveConfigCleanupCall{0x2AAB0, 0x255F0};
    inline constexpr tOffset ConfigCleanup{0x27F30, 0x22370};
    inline constexpr tOffset SettingsCategory{0x32DF58, 0x3458E0};
    inline constexpr tOffset SettingsSelection{0x5C1B1A4, 0x6454454};
    inline constexpr tOffset OpenSettings{0x1A9130, 0x1B8380};
    inline constexpr tOffset SettingsInput{0x1A9440, 0x1B8690};
    inline constexpr tOffset BuildSettings{0x1A8D50, 0x1B7FA0};
    inline constexpr tOffset DrawSettingsRowsCall{0x1A9038, 0x1B8288};
    inline constexpr tOffset InputSettingsRowsCall{0x1A94D1, 0x1B8721};
    inline constexpr tOffset SettingsHelpCall{0x1A9044, 0x1B8294};
    inline constexpr tOffset SettingsHelp{0x1A91C0, 0x1B8410};
    inline constexpr tOffset CycleSettingCall{0x1A9580, 0x1B87D0};
    inline constexpr tOffset CycleSetting{0x4D670, 0x4C8A0};
    inline constexpr tOffset SettingValueCall{0x1A8E69, 0x1B80B9};
    inline constexpr tOffset SettingValue{0x4D740, 0x4C970};
    inline constexpr tOffset DrawSelectorCall{0x1A89A4, 0x1B7BF4};
    inline constexpr tOffset DrawSelector{0x15BDE0, 0x165180};
    inline constexpr tOffset TitleWidth{0x1E1E60, 0x1F23D0};
    inline constexpr tOffset MenuPage{0xCBEF0, 0xC4290};
    inline constexpr tOffset PreparePage{0x1A8BC0, 0x1B7E10};
    inline constexpr tOffset SelectedRow{0x5C1B184, 0x6454434};
    inline constexpr tOffset MenuPageCall{0x1A87CB, 0x1B7A1B};
    inline constexpr tOffset PreparePageCall{0x1A87A8, 0x1B79F8};
    inline constexpr tOffset TitleWidthCall{0x15BEA4, 0x165244};
    inline constexpr tOffset SetTitleCall{0x1A8B39, 0x1B7D89};
    inline constexpr tOffset SetTitle{0x1ABAF0, 0x1BAB90};
    inline constexpr tOffset RefreshSlotsCall{0x1A8B41, 0x1B7D91};
    inline constexpr tOffset RefreshSlots{0x1AB2E0, 0x1BA530};
    inline constexpr tOffset TitleTextCall{0x1A897D, 0x1B7BCD};
    inline constexpr tOffset TitleText{0x4ED00, 0x4E000};
    inline constexpr tOffset PromptCall{0x1A88AF, 0x1B7AFF};
    inline constexpr tOffset LookupPrompt{0x1E1420, 0x1F1940};
    inline constexpr tOffset SlotStates{0x5C1B1B4, 0x6454470};
    inline constexpr tOffset SaveNames{0x5C1B1E8, 0x64544A8};
    inline constexpr tOffset SaveDates{0x5C1BF20, 0x64551E0};
} // namespace stories::salf::offset
