/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file timer_manager.h Definition of the TimerManager.
 * @note Don't include this file directly, include "timer.h" instead.
 */

#ifndef TIMER_MANAGER_H
#define TIMER_MANAGER_H

#include "../3rdparty/cpp-btree/btree_map.h"

template <typename TTimerType>
class BaseTimer;

/**
 * The TimerManager manages a single Timer-type.
 *
 * It allows for automatic registration and unregistration of timers like Interval and OneShot.
 *
 * Each Timer-type needs to implement the Elapsed() method, and distribute that to the timers if needed.
 */
template <typename TTimerType>
class TimerManager {
public:
	using TPeriod = typename TTimerType::TPeriod;
	using TElapsed = typename TTimerType::TElapsed;

	/* Avoid copying this object; it is a singleton object. */
	TimerManager(TimerManager const &) = delete;
	TimerManager &operator=(TimerManager const &) = delete;

	/**
	 * Register a timer.
	 *
	 * @param timer The timer to register.
	 */
	static void RegisterTimer(BaseTimer<TTimerType> &timer)
	{
#ifdef WITH_ASSERT
		Validate(timer.period);
#endif /* WITH_ASSERT */
		GetTimerState().Add(&timer);
	}

	/**
	 * Unregister a timer.
	 *
	 * @param timer The timer to unregister.
	 */
	static void UnregisterTimer(BaseTimer<TTimerType> &timer)
	{
		GetTimerState().Remove(&timer);
	}

	/**
	 * Change the period of a registered timer.
	 *
	 * @param timer The timer to change the period of.
	 * @param new_period The new period value.
	 */
	static void ChangeRegisteredTimerPeriod(BaseTimer<TTimerType> &timer, TPeriod new_period)
	{
		/* Unregistration and re-registration is necessary because the period is used as the sort key in TimerState::timers */
		if (TTimerType::ToSortKey(timer.period) == TTimerType::ToSortKey(new_period)) {
			/* Sort key has not changed. */
			timer.period = new_period;
		} else {
			UnregisterTimer(timer);
			timer.period = new_period;
			RegisterTimer(timer);
		}
	}

#ifdef WITH_ASSERT
private:
	/**
	 * Iterate timers for validation purposes, iteration is not in timer sort order.
	 */
	template <typename F>
	static void IterateTimersForValidation(F handler)
	{
		TimerState &state = GetTimerState();
		for (const auto &it : state.timers) {
			if (it.second != nullptr) handler(it.second);
		}
		for (const auto &it : state.new_timers) {
			handler(it);
		}
	}

public:
	/**
	 * Validate that a new period is actually valid.
	 *
	 * For most timers this is not an issue, but some want to make sure their
	 * period is unique, to ensure deterministic game-play.
	 *
	 * This is meant purely to protect a developer from making a mistake.
	 * As such, assert() when validation fails.
	 *
	 * @param period The period to validate.
	 */
	static void Validate(TPeriod period);
#endif /* WITH_ASSERT */

	/**
	 * Called when time for this timer elapsed.
	 *
	 * The implementation per type is different, but they all share a similar goal:
	 *   Call the Elapsed() method of all active timers.
	 *
	 * @param value The amount of time that has elapsed.
	 */
	static void Elapsed(TElapsed value);

private:
	struct TimerState {
		btree::btree_multimap<TPeriod, BaseTimer<TTimerType> *> timers; ///< Elements are only added/removed during ApplyUpdates. The timer pointer of elements may be cleared to nullptr at any time.
		std::vector<BaseTimer<TTimerType> *> new_timers;
		bool remove_pending = false;

		void Add(BaseTimer<TTimerType> *timer)
		{
			this->new_timers.push_back(timer);
		}

		void Remove(BaseTimer<TTimerType> *timer)
		{
			const TPeriod period = TTimerType::ToSortKey(timer->period);
			for (auto iter = this->timers.lower_bound(period); iter != this->timers.end() && iter->first == period; ++iter) {
				if (iter->second == timer) {
					iter->second = nullptr; // Clear the timer pointer but leave the element, to allow safe concurrent iteration.
					this->remove_pending = true;
					break;
				}
			}
			std::erase(this->new_timers, timer);
		}

		void ApplyUpdates()
		{
			if (this->remove_pending) {
				this->timers.erase_count_if(this->timers.begin(), this->timers.size(), [](const std::pair<TPeriod, BaseTimer<TTimerType> *> &it) -> bool {
					return it.second == nullptr;
				});
				this->remove_pending = false;
			}
			for (BaseTimer<TTimerType> *timer : this->new_timers) {
				this->timers.insert({ TTimerType::ToSortKey(timer->period), timer });
			}
			this->new_timers.clear();
		}
	};

	/**
	 * Singleton list, to store all the active timers.
	 * @return The set of timers.
	 */
	static TimerState &GetTimerState()
	{
		static TimerState timer_state;
		return timer_state;
	}

	/**
	 * Iterate timers for evaluation. Calls to this method must not be nested.
	 */
	template <typename F>
	static void IterateTimers(F handler)
	{
		TimerState &state = GetTimerState();
		state.ApplyUpdates();
		for (const auto &it : state.timers) {
			if (it.second != nullptr) handler(it.second);
		}
	}
};

#endif /* TIMER_MANAGER_H */
