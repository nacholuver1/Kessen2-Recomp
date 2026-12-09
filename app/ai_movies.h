// Sharper movies (opt-in): the player's own PC makes sharpened 2x copies of the game's pre-rendered movies, and the
// game shows them in place of the originals. Nothing made is shipped or committed (derived game data). "AI" in the
// names is from the first recipe, an AI upscaler.
//   Making them (ai_movies.cpp): `kessen2 --make-ai-movies --iso <disc>`, or the launcher's Sharper Movies row, which
//   runs that as a child process. Each movie off the disc image goes through the FFmpeg shipped next to the exe
//   (see kFilter) into movies\ai as H.264 (h264_mf).
//   Playing them (ai_movies_play.cpp): see aiMoviesDraw.
#pragma once

#include <filesystem>
#include <string>

namespace kessen2
{
    std::filesystem::path aiMoviesDir();                      // exeDir()/movies/ai: <start LBN>.mp4 per movie
    int aiMoviesMake(const std::filesystem::path &iso);       // the step itself; "progress <0-1> <text>" lines; exit code
    bool aiMoviesMade();                                      // every movie made with the current recipe
    bool aiMoviesCurrent();                                   // the folder holds the current recipe's movies (maybe not all)

    // The launcher runs the step as a child process of this exe.
    void aiMoviesSetIso(const std::filesystem::path &iso);    // the disc image this run uses
    void aiMoviesJobStart();
    void aiMoviesJobStop();
    bool aiMoviesJobRunning();
    bool aiMoviesJobFailed();
    double aiMoviesJobProgress();
    std::string aiMoviesJobMessage();

    // In game, from the present callback (between BeginDrawing and EndDrawing, after the frame is drawn): while a
    // movie plays whose upscaled copy exists, draws the copy's frame over the movie when it matches what the game shows.
    // The game keeps the timing and the sound; any mismatch leaves the original on screen.
    void aiMoviesDraw(bool movieOn);
    void aiMoviesShutdown();
}
