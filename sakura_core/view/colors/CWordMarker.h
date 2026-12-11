/*
	Copyright (C) 2026 Sakura Editor Organization
	Custom enhancement based on Sakura Editor.
	SPDX-License-Identifier: Zlib
*/
#ifndef SAKURA_CWORDMARKER_H_
#define SAKURA_CWORDMARKER_H_
#pragma once
#include <string>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

class CWordMarker final {
public:
	struct Entry { std::wstring word; unsigned color; bool enabled = true; };
	static constexpr unsigned CUSTOM_COLOR_FLAG = 0x80000000u;
	// COLORREF RGB(191, 224, 255): visible pale sky blue for automatic word matches.
	static constexpr unsigned AUTOMATIC_HIGHLIGHT_COLOR = 0x00FFE0BFu;
	static bool IsCustomColor(unsigned color) noexcept { return (color & CUSTOM_COLOR_FLAG) != 0; }
	static unsigned EncodeCustomColor(unsigned color) noexcept { return CUSTOM_COLOR_FLAG | (color & 0x00ffffffu); }
	static unsigned DecodeCustomColor(unsigned color) noexcept { return color & 0x00ffffffu; }
	static CWordMarker& Instance();
	uint64_t Generation() const noexcept { return m_generation; }
	const std::vector<Entry>& Entries() const noexcept { return m_entries; }
	bool Toggle(std::wstring word, unsigned color);
	bool SetColor(size_t index, unsigned color) noexcept;
	bool ToggleEnabled(size_t index) noexcept;
	unsigned NextColor(const std::vector<unsigned>& palette,
		const std::vector<unsigned>& unavailableColors = {}, unsigned currentColor = 0,
		size_t ignoredEntry = static_cast<size_t>(-1)) const noexcept;
	void ClearFixed() noexcept;
	void SetAutomatic(const void* document, std::wstring word);
	void ClearAutomatic(const void* document) noexcept;
	const std::wstring* AutomaticWord(const void* document) const noexcept;
	void SetAutomaticEnabled(bool enabled) noexcept;
	bool IsAutomaticEnabled() const noexcept { return m_automaticEnabled; }
	const std::wstring& AddedWordCharacters() const noexcept { return m_addedWordCharacters; }
	void SetAddedWordCharacters(std::wstring characters);
	bool IsWordCharacter(wchar_t character) const noexcept;
	bool ExpandWordRange(const wchar_t* text, int length, int* from, int* to) const noexcept;
	int Match(const void* document, const wchar_t* text, int length, int position, int* end) const noexcept;
	unsigned ColorAt(int index) const noexcept;
	void Load(const std::vector<Entry>& entries);
	// Add Start 2026-12-11 Codex: Import fixed markers without clearing this document’s automatic marker.
	void ReplaceFixed(const std::vector<Entry>& entries);
	// Add End 2026-12-11 Codex
private:
	std::vector<Entry> m_entries;
	std::unordered_map<wchar_t, std::vector<size_t>> m_singleCharacterIndex;
	std::unordered_map<const void*, std::wstring> m_automaticByDocument;
	std::wstring m_addedWordCharacters = L"_-";
	mutable const void* m_cachedAutomaticDocument = nullptr;
	mutable const std::wstring* m_cachedAutomatic = nullptr;
	bool m_automaticEnabled = true;
	uint64_t m_generation = 1;
	void RebuildIndex();
};
#endif
