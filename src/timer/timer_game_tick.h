/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file timer_game_tick.h Definition of the tick-based game-timer. */

#ifndef TIMER_GAME_TICK_H
#define TIMER_GAME_TICK_H

/**
 * Timer that represents the game-ticks. It will pause when the game is paused.
 *
 * @note Callbacks are executed in the game-thread.
 */
class TimerGameTick {
public:
	/** Different levels of priority to run the timers in. */
	enum class Priority : uint8_t {
		None, ///< These timers can be executed in any order; the order is not relevant.

		/* For all other priorities, the order is important.
		 * For safety, you can only setup a single timer on a single priority. */

		CompetitorTimeout, ///< Considering starting a new competitor/AI.
	};

	struct TPeriod {
		Priority priority;
		uint value;

		TPeriod(Priority priority, uint value) : priority(priority), value(value)
		{}

		/**
		 * Compare with another instance of this class.
		 * @param other The other instance.
		 * @return The std::strong_ordering of the comparison.
		 */
		constexpr auto operator<=>(const TPeriod &other) const noexcept
		{
			/* Sort by priority before value, such that changes in value for priorities other than NONE do not change the container order */
			if (this->priority != other.priority) return this->priority <=> other.priority;
			return this->value <=> other.value;
		}

		/**
		 * Compare with another instance of this class.
		 * @param other The other instance.
		 * @return \c true iff the other instance matches this value.
		 */
		constexpr bool operator==(const TPeriod &other) const noexcept
		{
			return this->priority == other.priority && this->value == other.value;
		}
	};

	using TElapsed = uint;
	struct TStorage {
		uint elapsed;
	};

	static TPeriod ToSortKey(TPeriod key)
	{
		/* For priority levels other than None, the value may change unexpectedly, and only one timer is allowed per priority level. */
		if (key.priority != Priority::None) key.value = 0;
		return key;
	}
};

#endif /* TIMER_GAME_TICK_H */
