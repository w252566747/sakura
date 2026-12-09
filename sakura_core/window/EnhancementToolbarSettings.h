#ifndef SAKURA_ENHANCEMENTTOOLBARSETTINGS_H_
#define SAKURA_ENHANCEMENTTOOLBARSETTINGS_H_
#pragma once

#include <cstdint>

namespace enhancementtoolbar {
	enum class Group : std::uint32_t {
		CurlSyntax = 1u << 0,
		RainbowBracket = 1u << 1,
		MarkerNavigation = 1u << 2,
		RealtimeFilter = 1u << 3,
		CSVTable = 1u << 4,
		CodeFolding = 1u << 5,
		MultiCursor = 1u << 6,
		MarkerNavigationButtons = 1u << 7,
	};

	inline constexpr std::uint32_t DEFAULT_VISIBILITY_MASK = (1u << 8) - 1u;
	inline constexpr std::uint32_t KNOWN_VISIBILITY_MASK = DEFAULT_VISIBILITY_MASK;
	inline constexpr std::uint32_t KNOWN_ENABLED_MASK = (1u << 7) - 1u;
	inline constexpr unsigned CODE_FOLDING_DEFAULTS_VERSION = 4;
	inline constexpr unsigned RAINBOW_BRACKET_DEFAULTS_VERSION = 5;
	inline constexpr unsigned DEFAULTS_VERSION = RAINBOW_BRACKET_DEFAULTS_VERSION;
	inline constexpr unsigned MARKER_NAVIGATION_VISIBILITY_VERSION = 1;
	inline constexpr unsigned CSV_TABLE_VISIBILITY_VERSION = 1;

	inline constexpr bool NeedsMarkerNavigationVisibilityMigration(unsigned version) noexcept
	{
		return version < MARKER_NAVIGATION_VISIBILITY_VERSION;
	}

	inline constexpr bool NeedsCSVTableVisibilityMigration(unsigned version) noexcept
	{
		return version < CSV_TABLE_VISIBILITY_VERSION;
	}

	inline constexpr bool NeedsCodeFoldingDefaultMigration(unsigned version) noexcept
	{
		return version < CODE_FOLDING_DEFAULTS_VERSION;
	}

	inline constexpr bool NeedsRainbowBracketDefaultMigration(unsigned version) noexcept
	{
		return version < RAINBOW_BRACKET_DEFAULTS_VERSION;
	}

	inline constexpr std::uint32_t DEFAULT_ENABLED_MASK = KNOWN_ENABLED_MASK &
		~static_cast<std::uint32_t>(Group::CodeFolding);

	inline std::uint32_t& VisibilityMaskStorage() noexcept
	{
		static std::uint32_t mask = DEFAULT_VISIBILITY_MASK;
		return mask;
	}

	inline std::uint32_t GetVisibilityMask() noexcept
	{
		return VisibilityMaskStorage();
	}

	inline void SetVisibilityMask(std::uint32_t mask) noexcept
	{
		VisibilityMaskStorage() = mask & KNOWN_VISIBILITY_MASK;
	}

	inline bool IsVisible(Group group) noexcept
	{
		return (GetVisibilityMask() & static_cast<std::uint32_t>(group)) != 0;
	}

	inline void SetVisible(Group group, bool visible) noexcept
	{
		const auto bit = static_cast<std::uint32_t>(group);
		auto& mask = VisibilityMaskStorage();
		mask = visible ? (mask | bit) : (mask & ~bit);
	}

	inline std::uint32_t& EnabledMaskStorage() noexcept
	{
		static std::uint32_t mask = DEFAULT_ENABLED_MASK;
		return mask;
	}

	inline std::uint32_t GetEnabledMask() noexcept { return EnabledMaskStorage(); }

	inline void SetEnabledMask(std::uint32_t mask) noexcept
	{
		EnabledMaskStorage() = mask & KNOWN_ENABLED_MASK;
	}

	inline bool IsEnabled(Group group) noexcept
	{
		return (GetEnabledMask() & static_cast<std::uint32_t>(group)) != 0;
	}
}

#endif // SAKURA_ENHANCEMENTTOOLBARSETTINGS_H_
