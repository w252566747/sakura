/*
	Copyright (C) 2026 Sakura Editor Organization
	Custom enhancement based on Sakura Editor.
	SPDX-License-Identifier: Zlib
*/
#include "StdAfx.h"
#include "CWordMarker.h"
#include "charset/charcode.h"
#include <algorithm>
#include <climits>
#include <cwchar>
#include <iterator>
#include <utility>

CWordMarker& CWordMarker::Instance()
{
	static CWordMarker instance;
	return instance;
}

bool CWordMarker::Toggle(std::wstring word, unsigned color)
{
	if (word.empty() || word.size() > static_cast<size_t>(INT_MAX) ||
		word.find(L'\0') != std::wstring::npos || word.find(L'\r') != std::wstring::npos || word.find(L'\n') != std::wstring::npos) return false;
	const auto found = std::find_if(m_entries.begin(), m_entries.end(), [&](const Entry& entry) {
		return entry.word == word;
	});
	if (found != m_entries.end()) {
		m_entries.erase(found);
		RebuildIndex();
		++m_generation;
		return true;
	}
	if (m_entries.size() >= 32) return false;
	m_entries.push_back({ std::move(word), color });
	RebuildIndex();
	++m_generation;
	return true;
}

bool CWordMarker::SetColor(size_t index, unsigned color) noexcept
{
	if (index >= m_entries.size()) return false;
	m_entries[index].color = color;
	++m_generation;
	return true;
}

bool CWordMarker::ToggleEnabled(size_t index) noexcept
{
	if (index >= m_entries.size()) return false;
	m_entries[index].enabled = !m_entries[index].enabled;
	++m_generation;
	return true;
}

unsigned CWordMarker::NextColor(const std::vector<unsigned>& palette,
	const std::vector<unsigned>& unavailableColors, unsigned currentColor, size_t ignoredEntry) const noexcept
{
	auto isBlocked = [&](unsigned color, unsigned storedColor) {
		const unsigned encoded = IsCustomColor(storedColor) ? storedColor : EncodeCustomColor(color);
		const bool unavailable = std::find(unavailableColors.begin(), unavailableColors.end(), color) != unavailableColors.end() ||
			std::find(unavailableColors.begin(), unavailableColors.end(), encoded) != unavailableColors.end();
		if (unavailable) return true;
		for (size_t index = 0; index < m_entries.size(); ++index) {
			if (index == ignoredEntry) continue;
			const unsigned assigned = m_entries[index].color;
			if (assigned == storedColor ||
				(IsCustomColor(assigned) && IsCustomColor(storedColor) && DecodeCustomColor(assigned) == color)) return true;
		}
		return false;
	};
	// Start just after the current choice. This makes repeated right-clicks move
	// predictably through the whole palette instead of restarting at its first
	// available entry; colors in use by other markers are skipped.
	size_t paletteStart = 0;
	for (size_t index = 0; index < palette.size(); ++index) {
		if (palette[index] == currentColor && currentColor != 0) {
			paletteStart = (index + 1) % palette.size();
			break;
		}
	}
	for (size_t offset = 0; offset < palette.size(); ++offset) {
		const size_t index = (paletteStart + offset) % palette.size();
		const unsigned color = palette[index];
		// Relative color zero maps to COLORIDX_SEARCH (yellow), reserved for Find.
		if (color == 0 || std::find(palette.begin(), palette.begin() + index, color) != palette.begin() + index) continue;
		if (!isBlocked(color, color)) return color;
	}
	// Continue with distinct pastel colors once the user's configured Sakura
	// search palette is exhausted. These values are stored in the existing INI
	// color field and do not require a shared-memory layout change.
	static constexpr unsigned customColors[] = {
		0x00a6d8ff, 0x00a6f0c9, 0x00e4b3ff, 0x00ffd1a6, 0x00a6efff, 0x00f2c1d9,
		0x00b9e9a6, 0x00b6c7ff, 0x00ffe6a6, 0x00a6c5e8, 0x00f5aaa6, 0x00a6e4d8,
		0x00d3b4e8, 0x00cce0a6, 0x00e8c6a6, 0x00a6d5d0, 0x00d4d0ff, 0x00ffc2d1,
		0x00c1edb0, 0x00f3d2a6, 0x00a6b9e8, 0x00f0b9e8, 0x00a6e3b2, 0x00d9e9a6,
		0x00b3d2f2, 0x00f1c0b0, 0x00a6eadf, 0x00cbb2f0, 0x00e8dfa6, 0x00b4e6c2,
		0x00f0b4ca, 0x00b0cee8
	};
	size_t colorStart = 0;
	if (IsCustomColor(currentColor)) {
		const unsigned decodedCurrent = DecodeCustomColor(currentColor);
		for (size_t index = 0; index < std::size(customColors); ++index) {
			if (customColors[index] == decodedCurrent) {
				colorStart = (index + 1) % std::size(customColors);
				break;
			}
		}
	}
	for (size_t offset = 0; offset < std::size(customColors); ++offset) {
		const unsigned color = customColors[(colorStart + offset) % std::size(customColors)];
		if (!isBlocked(color, EncodeCustomColor(color))) return EncodeCustomColor(color);
	}
	// A full marker set can consume the complete palette. In that case keep the
	// current assignment rather than silently duplicating another label's color.
	return 0;
}

void CWordMarker::ClearFixed() noexcept
{
	m_entries.clear();
	m_singleCharacterIndex.clear();
	++m_generation;
}

void CWordMarker::RebuildIndex()
{
	m_singleCharacterIndex.clear();
	for (size_t index = 0; index < m_entries.size(); ++index) {
		const auto& word = m_entries[index].word;
		m_singleCharacterIndex[word.front()].push_back(index);
	}
}

void CWordMarker::SetAutomatic(const void* document, std::wstring word)
{
	if (document == nullptr || word.empty() || word.size() > static_cast<size_t>(INT_MAX) ||
		word.find(L'\0') != std::wstring::npos || word.find(L'\r') != std::wstring::npos || word.find(L'\n') != std::wstring::npos) {
		ClearAutomatic(document);
		return;
	}
	m_automaticByDocument[document] = std::move(word);
	m_cachedAutomaticDocument = nullptr;
	m_cachedAutomatic = nullptr;
	++m_generation;
}

void CWordMarker::ClearAutomatic(const void* document) noexcept
{
	m_automaticByDocument.erase(document);
	m_cachedAutomaticDocument = nullptr;
	m_cachedAutomatic = nullptr;
	++m_generation;
}

void CWordMarker::SetAutomaticEnabled(bool enabled) noexcept
{
	if (m_automaticEnabled == enabled) return;
	m_automaticEnabled = enabled;
	++m_generation;
}

void CWordMarker::SetAddedWordCharacters(std::wstring characters)
{
	characters.erase(std::remove_if(characters.begin(), characters.end(), [](wchar_t character) {
		return character == L'\0' || character == L'\r' || character == L'\n';
	}), characters.end());
	if (characters.size() > 64) characters.resize(64);
	if (m_addedWordCharacters == characters) return;
	m_addedWordCharacters = std::move(characters);
	++m_generation;
}

bool CWordMarker::IsWordCharacter(wchar_t character) const noexcept
{
	return IS_KEYWORD_CHAR(character) || m_addedWordCharacters.find(character) != std::wstring::npos;
}

bool CWordMarker::ExpandWordRange(const wchar_t* text, int length, int* from, int* to) const noexcept
{
	if (!text || !from || !to || m_addedWordCharacters.empty() || *from < 0 || *to < *from || *to > length) return false;
	const int originalFrom = *from;
	const int originalTo = *to;
	while (*from > 0 && IsWordCharacter(text[*from - 1])) --*from;
	while (*to < length && IsWordCharacter(text[*to])) ++*to;
	return *from != originalFrom || *to != originalTo;
}

const std::wstring* CWordMarker::AutomaticWord(const void* document) const noexcept
{
	const auto found = m_automaticByDocument.find(document);
	return found == m_automaticByDocument.end() ? nullptr : &found->second;
}

int CWordMarker::Match(const void* document, const wchar_t* text, int length, int position, int* end) const noexcept
{
	if (!text || !end || position < 0 || position >= length) return 0;
	int bestIndex = 0;
	size_t bestLength = 0;
	auto considerCandidates = [&](const std::vector<size_t>* candidates) {
		if (!candidates) return;
		for (const size_t index : *candidates) {
			if (!m_entries[index].enabled) continue;
			const auto& word = m_entries[index].word;
			if (word.size() > bestLength && word.size() <= static_cast<size_t>(length - position) &&
				(position == 0 || !IsWordCharacter(text[position - 1])) &&
				(position + static_cast<int>(word.size()) >= length || !IsWordCharacter(text[position + word.size()])) &&
				wmemcmp(text + position, word.data(), word.size()) == 0) {
				bestLength = word.size();
				bestIndex = static_cast<int>(index + 1);
			}
		}
	};
	const auto candidates = m_singleCharacterIndex.find(text[position]);
	considerCandidates(candidates == m_singleCharacterIndex.end() ? nullptr : &candidates->second);
	if (m_cachedAutomaticDocument != document) {
		const auto automatic = m_automaticByDocument.find(document);
		m_cachedAutomaticDocument = document;
		m_cachedAutomatic = automatic == m_automaticByDocument.end() ? nullptr : &automatic->second;
	}
	if (m_automaticEnabled && m_cachedAutomatic && !m_cachedAutomatic->empty() &&
		m_cachedAutomatic->size() > bestLength && m_cachedAutomatic->size() <= static_cast<size_t>(length - position) &&
		text[position] == m_cachedAutomatic->front() &&
		wmemcmp(text + position, m_cachedAutomatic->data(), m_cachedAutomatic->size()) == 0) {
		bestLength = m_cachedAutomatic->size();
		bestIndex = 33; // reserved automatic marker slot
	}
	if (bestIndex != 0) *end = position + static_cast<int>(bestLength);
	return bestIndex;
}

unsigned CWordMarker::ColorAt(int index) const noexcept
{
	return index > 0 && static_cast<size_t>(index) <= m_entries.size()
		? m_entries[index - 1].color : 0u;
}

void CWordMarker::Load(const std::vector<Entry>& entries)
{
	m_entries.clear();
	for (const auto& entry : entries) {
		if (m_entries.size() >= 32) break;
		if (entry.word.empty() || entry.word.size() > static_cast<size_t>(INT_MAX) ||
			entry.word.find(L'\0') != std::wstring::npos || entry.word.find(L'\r') != std::wstring::npos ||
			entry.word.find(L'\n') != std::wstring::npos) continue;
		if (std::any_of(m_entries.begin(), m_entries.end(), [&](const Entry& current) { return current.word == entry.word; })) continue;
		Entry loaded = entry;
		if (loaded.color == 0) loaded.color = NextColor({}, {});
		if (std::any_of(m_entries.begin(), m_entries.end(), [&](const Entry& current) { return current.color == loaded.color; })) {
			loaded.color = NextColor({}, {});
		}
		m_entries.push_back(std::move(loaded));
	}
	RebuildIndex();
	m_automaticByDocument.clear();
	m_cachedAutomaticDocument = nullptr;
	m_cachedAutomatic = nullptr;
	++m_generation;
}

// Add Start 2026-12-11 Codex: Keep document-local automatic selections during cross-window synchronization.
void CWordMarker::ReplaceFixed(const std::vector<Entry>& entries)
{
	CWordMarker replacement;
	replacement.Load(entries);
	m_entries.swap(replacement.m_entries);
	m_singleCharacterIndex.swap(replacement.m_singleCharacterIndex);
	++m_generation;
}
// Add End 2026-12-11 Codex
