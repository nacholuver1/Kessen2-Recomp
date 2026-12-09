// AI-upscaled movies in game (see ai_movies.h): the movie's upscaled MP4 is decoded ahead on a thread, and each
// presented frame is checked against what the game shows before the upscaled one is drawn over it.
//   Which movie: the LBN of the game's last sceCdStStart (fork CD.cpp) names movies\ai\<lbn>.mp4.
//   Which frame: the number of the last picture the MPEG HLE handed the game (fork MPEG.cpp, from its PTS), and the
//   frames a few either side of it, compared on a 48 x 27 grid of brightness inside the movie's area; the closest
//   one under the threshold is drawn, else nothing (the original stays). The game's sound and timing are untouched.
#include "ai_movies.h"
#include "settings.h"

#include "raylib.h"

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

uint32_t ps2CdStreamStartLbn();  // fork, CD.cpp
uint64_t ps2MpegLastPicture();   // fork, MPEG.cpp: (stream generation << 32) | picture number
bool ps2PresentedFrame(const uint8_t **rgba, uint32_t *w, uint32_t *h, float *src4, float *dst4); // fork, ps2_runtime.cpp
uint32_t ps2MpegPictureHeight(); // fork, MPEG.cpp: height of the last picture handed to the game

namespace kessen2
{
    namespace
    {
        constexpr int kGridW = 48, kGridH = 27;
        constexpr int kBehind = 4, kAhead = 6;   // frames kept either side of the game's picture
        // Mean brightness difference (0-255) of the grid cells still taken as the same frame. Dark, noisy scenes sit
        // near 10-16 (the upscaler smooths the MPEG noise away); a different shot is far above.
        constexpr double kMatchLimit = 24.0;
        // While a movie keeps matching, a looser limit, so the picture does not flip between upscaled and original
        // on a hard frame (a flash, heavy noise); a cut to a different shot still lands far above it.
        constexpr double kStickyLimit = 40.0;
        constexpr float kFrameW = 640.0f, kFrameH = 448.0f; // the game's display frame the movie sits in

        struct Frame
        {
            uint32_t number = 0;
            std::vector<uint8_t> rgba;
            std::vector<uint8_t> grid; // kGridW x kGridH brightness
        };

        // Mean brightness of each grid cell (6 x 6 samples spread over the cell), so noise, sharpening and scaling
        // matter little.
        void sampleGrid(const uint8_t *rgba, int w, int h, float x0, float y0, float rw, float rh, uint8_t *out)
        {
            const float cw = rw / kGridW, ch = rh / kGridH;
            for (int gy = 0; gy < kGridH; ++gy)
                for (int gx = 0; gx < kGridW; ++gx)
                {
                    int sum = 0;
                    for (int sy = 0; sy < 6; ++sy)
                        for (int sx = 0; sx < 6; ++sx)
                        {
                            const int x = std::clamp(int(x0 + (gx + (sx + 0.5f) / 6.0f) * cw), 0, w - 1);
                            const int y = std::clamp(int(y0 + (gy + (sy + 0.5f) / 6.0f) * ch), 0, h - 1);
                            const uint8_t *p = rgba + (size_t(y) * w + x) * 4;
                            sum += (p[0] * 77 + p[1] * 150 + p[2] * 29) >> 8;
                        }
                    out[gy * kGridW + gx] = uint8_t(sum / 36);
                }
        }

        class Decoder
        {
        public:
            explicit Decoder(const std::string &path) : m_path(path) { m_thread = std::thread([this] { run(); }); }
            ~Decoder()
            {
                {
                    std::lock_guard<std::mutex> lock(m_mu);
                    m_quit = true;
                }
                m_cv.notify_all();
                m_thread.join();
            }
            int width() const { return m_w.load(); }
            int height() const { return m_h.load(); }
            bool failed() const { return m_failed.load(); }
            uint32_t count() const { return m_decoded.load(); }

            // The game is at picture `wanted`: frames before wanted - kBehind go, decoding runs to wanted + kAhead.
            void want(uint32_t wanted)
            {
                {
                    std::lock_guard<std::mutex> lock(m_mu);
                    m_wanted = wanted;
                    while (!m_frames.empty() && m_frames.front()->number + kBehind < wanted)
                        m_frames.pop_front();
                }
                m_cv.notify_all();
            }

            // The kept frame closest to the game's picture on the grid, if under the limit.
            std::shared_ptr<Frame> match(uint32_t wanted, const uint8_t *grid, double &best, double limit)
            {
                std::lock_guard<std::mutex> lock(m_mu);
                std::shared_ptr<Frame> pick;
                best = 1e9;
                double bestScore = 1e9;
                for (const auto &f : m_frames)
                {
                    if (f->number + kBehind < wanted || f->number > wanted + 2)
                        continue;
                    int diff = 0;
                    for (int i = 0; i < kGridW * kGridH; ++i)
                        diff += std::abs(int(f->grid[i]) - int(grid[i]));
                    const double mean = double(diff) / (kGridW * kGridH);
                    // Near-identical neighbours (a still shot) go to the one nearest the game's picture number.
                    const double score = mean + 0.25 * std::abs(int64_t(f->number) - int64_t(wanted));
                    if (score < bestScore)
                        bestScore = score, best = mean, pick = f;
                }
                return best <= limit ? pick : nullptr;
            }

        private:
            void run()
            {
                AVFormatContext *fmt = nullptr;
                AVCodecContext *ctx = nullptr;
                SwsContext *sws = nullptr;
                AVPacket *pkt = av_packet_alloc();
                AVFrame *frm = av_frame_alloc();
                int stream = -1;
                bool ok = avformat_open_input(&fmt, m_path.c_str(), nullptr, nullptr) == 0 &&
                          avformat_find_stream_info(fmt, nullptr) >= 0 &&
                          (stream = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0)) >= 0;
                if (ok)
                {
                    const AVCodecParameters *par = fmt->streams[stream]->codecpar;
                    const AVCodec *codec = avcodec_find_decoder(par->codec_id);
                    ctx = codec ? avcodec_alloc_context3(codec) : nullptr;
                    ok = ctx && avcodec_parameters_to_context(ctx, par) >= 0;
                    if (ok)
                    {
                        ctx->thread_count = 2;
                        ok = avcodec_open2(ctx, codec, nullptr) == 0;
                    }
                }
                uint32_t number = 0;
                auto take = [&]() -> bool
                {
                    while (avcodec_receive_frame(ctx, frm) == 0)
                    {
                        const int w = frm->width, h = frm->height;
                        sws = sws_getCachedContext(sws, w, h, AVPixelFormat(frm->format), w, h, AV_PIX_FMT_RGBA,
                                                   SWS_POINT, nullptr, nullptr, nullptr);
                        auto f = std::make_shared<Frame>();
                        f->number = number++;
                        f->rgba.resize(size_t(w) * h * 4);
                        uint8_t *dst[1] = {f->rgba.data()};
                        const int stride[1] = {w * 4};
                        if (!sws || sws_scale(sws, frm->data, frm->linesize, 0, h, dst, stride) != h)
                            return false;
                        f->grid.resize(kGridW * kGridH);
                        sampleGrid(f->rgba.data(), w, h, 0.0f, 0.0f, float(w), float(h), f->grid.data());
                        m_w = w;
                        m_h = h;
                        m_decoded = number;
                        std::unique_lock<std::mutex> lock(m_mu);
                        m_cv.wait(lock, [&] { return m_quit || f->number <= m_wanted + kAhead; });
                        if (m_quit)
                            return false;
                        if (f->number + kBehind >= m_wanted)
                            m_frames.push_back(std::move(f));
                    }
                    return true;
                };
                while (ok)
                {
                    const int r = av_read_frame(fmt, pkt);
                    if (r < 0)
                    {
                        avcodec_send_packet(ctx, nullptr);
                        take();
                        break;
                    }
                    if (pkt->stream_index == stream && avcodec_send_packet(ctx, pkt) >= 0 && !take())
                        ok = false;
                    av_packet_unref(pkt);
                }
                if (number == 0)
                    m_failed = true;
                sws_freeContext(sws);
                av_frame_free(&frm);
                av_packet_free(&pkt);
                avcodec_free_context(&ctx);
                avformat_close_input(&fmt);
            }

            std::string m_path;
            std::thread m_thread;
            std::mutex m_mu;
            std::condition_variable m_cv;
            std::deque<std::shared_ptr<Frame>> m_frames;
            uint32_t m_wanted = 0;
            bool m_quit = false;
            std::atomic<int> m_w{0}, m_h{0};
            std::atomic<bool> m_failed{false};
            std::atomic<uint32_t> m_decoded{0};
        };

        std::unique_ptr<Decoder> g_dec;
        uint32_t g_lbn = 0;
        uint64_t g_generation = ~0ull;
        int g_idle = 0;
        Texture2D g_tex{};
        uint32_t g_texNumber = UINT32_MAX;
        uint64_t g_drawn = 0, g_missed = 0, g_missNoFrame = 0, g_missOver = 0;
        double g_worst = 0.0, g_overSum = 0.0;
        int g_sinceDrawn = 1000; // presents since the last upscaled frame

        void closeMovie()
        {
            if (!g_dec)
                return;
            std::cout << "[ai-movies] " << g_lbn << ".mp4 ended: " << g_drawn << " of " << (g_drawn + g_missed)
                      << " presented frames drawn upscaled (" << g_dec->count() << " decoded, worst match taken "
                      << g_worst << "; missed: " << g_missNoFrame << " with no frame at hand, " << g_missOver
                      << " over the limit, mean " << (g_missOver ? g_overSum / g_missOver : 0.0) << ")" << std::endl;
            g_dec.reset();
            g_drawn = g_missed = g_missNoFrame = g_missOver = 0;
            g_worst = g_overSum = 0.0;
            g_sinceDrawn = 1000;
            g_texNumber = UINT32_MAX;
        }
    }

    void moviesDrawEdgeMask(bool movieOn)
    {
        // A letterboxed movie (640x352 in the 640x448 frame) drawn upscaled shows a thin line at its bottom edge: the
        // GS samples one row past the movie texture. The movies' own last 17 rows are black, so its last 2 rows and 1
        // below go black. Full-height pictures (the KOEI logo) are left alone.
        const uint32_t ph = ps2MpegPictureHeight();
        const uint8_t *rgba = nullptr;
        uint32_t fw = 0, fh = 0;
        float src[4], dst[4];
        if (!movieOn || ph == 0 || ph + 8 > uint32_t(kFrameH) || !ps2PresentedFrame(&rgba, &fw, &fh, src, dst) ||
            src[3] <= 0.0f)
            return;
        const float sy = fh / kFrameH;
        const float bottom = (kFrameH + ph) * 0.5f * sy;
        const float top = std::max(bottom - 2.0f * sy, src[1]), end = std::min(bottom + 1.0f * sy, src[1] + src[3]);
        if (end <= top)
            return;
        const float ky = dst[3] / src[3];
        DrawRectangleRec(Rectangle{dst[0], dst[1] + (top - src[1]) * ky, dst[2], (end - top) * ky}, BLACK);
    }

    void aiMoviesDraw(bool movieOn)
    {
        moviesDrawEdgeMask(movieOn);
        if (!activeSettings().aiMovies)
            return;
        const uint64_t pic = ps2MpegLastPicture();
        const uint64_t generation = pic >> 32;
        const uint32_t number = uint32_t(pic);
        if (!movieOn)
        {
            if (g_dec && ++g_idle > 30)
                closeMovie();
            return;
        }
        g_idle = 0;
        if (generation != g_generation)
        {
            closeMovie();
            g_generation = generation;
            g_lbn = ps2CdStreamStartLbn();
            const std::filesystem::path p = aiMoviesDir() / (std::to_string(g_lbn) + ".mp4");
            std::error_code ec;
            if (std::filesystem::is_regular_file(p, ec) && aiMoviesCurrent()) // an older recipe's copy is not shown
            {
                const auto u8 = p.u8string();
                g_dec = std::make_unique<Decoder>(std::string(reinterpret_cast<const char *>(u8.c_str())));
                std::cout << "[ai-movies] " << g_lbn << ".mp4 opened" << std::endl;
            }
        }
        if (!g_dec || g_dec->failed())
            return;
        g_dec->want(number);

        const uint8_t *rgba = nullptr;
        uint32_t fw = 0, fh = 0;
        float src[4], dst[4];
        const int mw = g_dec->width(), mh = g_dec->height();
        if (!ps2PresentedFrame(&rgba, &fw, &fh, src, dst) || !rgba || mw <= 0 || mh <= 0)
        {
            ++g_missed, ++g_missNoFrame;
            return;
        }
        // The movie's area in the presented frame: the full width, centred in height (640x352 in 640x448 here; the
        // upscaled copy is twice the movie's size).
        const float sx = fw / kFrameW, sy = fh / kFrameH;
        const float movieH = std::min(kFrameH, mh * 0.5f) * sy;
        const float my0 = (fh - movieH) * 0.5f, mx0 = 0.0f, movieW = float(fw);
        (void)sx;
        uint8_t grid[kGridW * kGridH];
        sampleGrid(rgba, int(fw), int(fh), mx0, my0, movieW, movieH, grid);
        double best = 0.0;
        const bool sticky = g_drawn > 0 && g_sinceDrawn < 15;
        const std::shared_ptr<Frame> f = g_dec->match(number, grid, best, sticky ? kStickyLimit : kMatchLimit);
        ++g_sinceDrawn;
        if (!f)
        {
            ++g_missed;
            if (best > 1e8)
                ++g_missNoFrame;
            else
                ++g_missOver, g_overSum += best;
            return;
        }
        ++g_drawn;
        g_sinceDrawn = 0;
        g_worst = std::max(g_worst, best);
        if (g_tex.id == 0 || g_tex.width != mw || g_tex.height != mh)
        {
            if (g_tex.id != 0)
                UnloadTexture(g_tex);
            Image blank = GenImageColor(mw, mh, BLACK);
            g_tex = LoadTextureFromImage(blank);
            UnloadImage(blank);
            SetTextureFilter(g_tex, TEXTURE_FILTER_BILINEAR);
            g_texNumber = UINT32_MAX;
        }
        if (g_texNumber != f->number)
        {
            UpdateTexture(g_tex, f->rgba.data());
            g_texNumber = f->number;
        }
        // Only the part of the movie inside the shown source rows (a zoomed movie loses its top and bottom).
        const float top = std::max(my0, src[1]), bottom = std::min(my0 + movieH, src[1] + src[3]);
        if (bottom <= top || src[2] <= 0.0f || src[3] <= 0.0f)
            return;
        const float kx = dst[2] / src[2], ky = dst[3] / src[3];
        const Rectangle texRect{0.0f, (top - my0) / movieH * mh, float(mw), (bottom - top) / movieH * mh};
        const Rectangle screen{dst[0] + (mx0 - src[0]) * kx, dst[1] + (top - src[1]) * ky, movieW * kx, (bottom - top) * ky};
        DrawTexturePro(g_tex, texRect, screen, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
        moviesDrawEdgeMask(movieOn); // the upscaled frame's own bottom edge too
    }

    void aiMoviesShutdown()
    {
        closeMovie(); // the texture goes with the window's GL context
    }
}
