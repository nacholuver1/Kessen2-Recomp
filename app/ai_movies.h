// AI-upscaled movies (opt-in): the player's own PC upscales the game's pre-rendered movies, and the game shows them
// in place of the originals. Nothing upscaled is shipped or committed (derived game data).
//   Making them (ai_movies.cpp): `kessen2 --make-ai-movies --iso <disc>`, or the launcher's AI Movies row, which runs
//   that as a child process. Downloads Real-ESRGAN (pinned SHA-256), decodes each movie off the disc image with the
//   FFmpeg shipped next to the exe, upscales x2 with realesr-animevideov3, encodes H.264 (h264_mf) into movies\ai.
//   Playing them (ai_movies_play.cpp): see aiMoviesDraw.
#pragma once

#include <filesystem>
#include <string>

namespace kessen2
{
    std::filesystem::path aiMoviesDir();                      // exeDir()/movies/ai: <start LBN>.mp4 per movie
    int aiMoviesMake(const std::filesystem::path &iso);       // the step itself; "progress <0-1> <text>" lines; exit code
    bool aiMoviesMade();                                      // every movie made with the current recipe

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
