#pragma once

#include "bpm_game_library.h"

#include <QPixmap>

#include <memory>

namespace bpm
{
	class movie_player
	{
	public:
		movie_player();
		~movie_player();

		void play(const game_ptr& game, bool video, bool music);
		void stop();

		QPixmap frame(const game_ptr& game) const;

	private:
		class source;

		std::unique_ptr<source> m_source;
		game_ptr m_game;
		bool m_video = false;
		bool m_music = false;
	};
}
