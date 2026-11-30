#pragma once

#include "bpm_game_library.h"

#include <QElapsedTimer>
#include <QPixmap>

#include <memory>

namespace bpm
{
	class movie_player
	{
	public:
		movie_player();
		~movie_player();

		void play(const game_ptr& game, bool video, bool music, bool fade_in);
		void stop();

		QPixmap frame(const game_ptr& game) const;
		qreal frame_opacity() const;

	private:
		class source;

		std::unique_ptr<source> m_source;
		game_ptr m_game;
		bool m_video = false;
		bool m_music = false;
		bool m_fade_in = true;
	};
}
