#pragma once
// Finding songs. You describe what you want to hear; Claude (when it is set up) turns that into a few
// searches; Pebble runs them on Audius, a free catalogue of full songs shared by independent artists,
// and keeps a short list. Claude never supplies links or songs itself: everything listed exists.
#include <memory>
#include <string>
#include <vector>

#include "../ai/Claude.h"

namespace pebble {

struct Song {
  std::wstring id;  // Audius track id: letters and digits only
  std::wstring title, artist;
  int seconds = 0;
};

struct SongQuery {
  std::wstring words;
  std::wstring genre, mood;  // one of the catalogue's own names, or empty for any
  bool operator==(const SongQuery&) const = default;
};

constexpr size_t kMaxSongs = 20;  // about an hour or more: it plays on by itself
constexpr size_t kMaxSongQueries = 4;
constexpr size_t kMaxSongPrompt = 300;

// The one-click starters. They have fixed searches, so they never use the AI.
struct SongPreset {
  const wchar_t* name;
  std::vector<SongQuery> queries;
};
const std::vector<SongPreset>& SongPresets();

std::string SongSchema();
std::string SongSystemPrompt();
// Reads Claude's answer: false when nothing usable is in it. Unknown genres and moods are dropped.
bool ReadSongPlan(const Json& result, std::vector<SongQuery>& out);
// Without AI: the prompt's own words, with a genre when it names one.
std::vector<SongQuery> PlanFromWords(const std::wstring& prompt);

// Looser searches for when those find too little: the catalogue wants every word to match, so any
// mood, then fewer words, then any genre.
std::vector<SongQuery> Widen(const std::vector<SongQuery>& queries);

std::wstring SongSearchUrl(const SongQuery& q);
std::wstring SongStreamUrl(const std::wstring& id);
// Reads a search answer; leaves out what can't be played freely, talk, and clips under a minute.
std::vector<Song> ReadSongs(const std::string& json);
// Takes turns between the searches; no repeats, at most two songs by one artist.
std::vector<Song> MixSongs(const std::vector<std::vector<Song>>& lists, size_t max = kMaxSongs);
std::wstring SongLength(int seconds);  // "3:05", "1:02:10"

struct SongResult {
  std::vector<Song> songs;
  std::vector<SongQuery> queries;
  bool usedAi = false;
  AiError aiError = AiError::None;  // why the AI wasn't used, when it was asked
  bool offline = false;
  int id = 0;
};
// Blocks: run on a worker. useAi: ask Claude first (claudeExe, or the installed one when empty).
SongResult FindSongs(const std::wstring& prompt, bool useAi, const std::wstring& claudeExe, ClaudeCall& call);

}  // namespace pebble
