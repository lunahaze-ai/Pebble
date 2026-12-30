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
  int voice = 0;  // how likely someone sings on it: 2 and up yes, below 0 no (see VoiceScore)
  int likes = 0;
  bool sleepy = false;  // its uploader calls it peaceful, sad and so on
};

struct SongQuery {
  std::wstring words;        // empty: the genre's all-time chart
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
  bool sung = true;
};
const std::vector<SongPreset>& SongPresets();

// Songs are sung by default; instrumental music only when the wish says so ("lofi beats", "no vocals").
bool WantsSinging(const std::wstring& prompt);
constexpr int kSung = 2;
// The catalogue doesn't say whether a track has singing, so this weighs its genre, title and tags.
int VoiceScore(const std::wstring& title, const std::wstring& tags, const std::wstring& artist, const std::wstring& genre, int seconds);
constexpr int kLiked = 50;  // songs with this many likes come before the rest
// What suits the wish, best first: well-liked sung songs (or ones without singing), then the others, then,
// only when those are few, the ones it can't tell about. Never one that is clearly the other kind.
std::vector<Song> PickSongs(const std::vector<std::vector<Song>>& lists, bool sung);

// What a chart offers: its best 30 that suit, nothing sleepy among sung ones, in a new order for each seed.
std::vector<Song> FromChart(std::vector<Song> chart, bool sung, unsigned seed);

std::string SongSchema();
std::string SongSystemPrompt();
// Reads Claude's answer: false when nothing usable is in it. Unknown genres and moods are dropped.
bool ReadSongPlan(const Json& result, std::vector<SongQuery>& out, bool* sung = nullptr);
// Without AI: the prompt's own words, with a genre when it names one, or in genres that are sung.
std::vector<SongQuery> PlanFromWords(const std::wstring& prompt);

// Looser searches for when those find too little: the catalogue wants every word to match, so any
// mood, then fewer words, then any genre.
std::vector<SongQuery> Widen(const std::vector<SongQuery>& queries);

std::wstring SongSearchUrl(const SongQuery& q);
std::wstring SongStreamUrl(const std::wstring& id);
// Reads a search answer; leaves out what can't be played freely, talk, clips under a minute, tracks
// made by AI or sung by a voice synthesizer, and filler uploads nobody follows.
std::vector<Song> ReadSongs(const std::string& json);
// Takes turns between the searches; no repeats, at most two songs by one artist.
std::vector<Song> MixSongs(const std::vector<std::vector<Song>>& lists, size_t max = kMaxSongs);
std::wstring SongLength(int seconds);  // "3:05", "1:02:10"

struct SongResult {
  std::vector<Song> songs;
  std::vector<SongQuery> queries;
  bool sung = true;
  bool usedAi = false;
  AiError aiError = AiError::None;  // why the AI wasn't used, when it was asked
  bool offline = false;
  int id = 0;
};
// Blocks: run on a worker. useAi: ask Claude first (claudeExe, or the installed one when empty).
SongResult FindSongs(const std::wstring& prompt, bool useAi, const std::wstring& claudeExe, ClaudeCall& call);

}  // namespace pebble
