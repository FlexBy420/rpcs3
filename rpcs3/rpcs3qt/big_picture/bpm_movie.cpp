#include "stdafx.h"
#include "bpm_movie.h"

#include "rpcs3qt/qt_video_source.h"
#include "Emu/system_utils.hpp"

#include <algorithm>

namespace bpm
{
	class movie_player::source : public qt_video_source
	{
	public:
		source()
			: qt_video_source(false)
		{
			set_image_change_callback([this](const QVideoFrame& frame)
			{
				if (QPixmap pixmap = get_movie_image(frame); !pixmap.isNull())
				{
					if (m_frame.isNull())
					{
						m_first_frame.start();
					}

					m_frame = std::move(pixmap);
				}
			});
		}

		QPixmap m_frame;
		QElapsedTimer m_first_frame;
	};

	movie_player::movie_player() = default;

	movie_player::~movie_player()
	{
		stop();
	}

	void movie_player::play(const game_ptr& game, bool video, bool music, bool fade_in)
	{
		if (game == m_game && video == m_video && music == m_music && fade_in == m_fade_in)
		{
			return;
		}

		stop();

		if (!game || (!video && !music))
		{
			return;
		}

		m_game = game;
		m_video = video;
		m_music = music;
		m_fade_in = fade_in;

		const GameInfo& info = *game->info;

		m_source = std::make_unique<source>();
		m_source->set_fade_in(fade_in);

		if (info.is_iso_file)
		{
			m_source->set_iso_path(info.path);
		}

		if (video)
		{
			// Don't rely on the game list here. It only knows the paths if hover movies are enabled there.
			const auto [path, in_archive] = rpcs3::utils::get_game_content_path(game_content_type::content_video, info);
			m_source->set_video_path(path, in_archive);
		}

		if (music)
		{
			const auto [path, in_archive] = rpcs3::utils::get_game_content_path(game_content_type::content_sound, info);
			m_source->set_audio_path(path, in_archive);
		}

		m_source->set_active(true);
	}

	void movie_player::stop()
	{
		if (m_source)
		{
			m_source->set_active(false);
			m_source.reset();
		}

		m_game.reset();
	}

	QPixmap movie_player::frame(const game_ptr& game) const
	{
		if (!m_source || game != m_game || !m_source->get_active())
		{
			return {};
		}

		return m_source->m_frame;
	}

	qreal movie_player::frame_opacity() const
	{
		if (!m_fade_in || !m_source || !m_source->m_first_frame.isValid())
		{
			return 1.0;
		}

		return std::clamp(m_source->m_first_frame.elapsed() / 800.0, 0.0, 1.0);
	}
}
