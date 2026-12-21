/*
 * enumerable_thread_specific.h - drop-in replacement for Intel oneTBB
 *
 * Part of the VCMI Nintendo Switch port. VCMI keeps one Lua state per thread
 * and script in one of these (LuaScriptPool), and the client, the network
 * thread, the in-process server and the AI threads all run scripts, so every
 * thread must get its own value, as with oneTBB.
 *
 * oneTBB's worker threads live for the whole game, so its values are never
 * released early. The port's AI threads end after every task instead, so a
 * thread's value is destroyed when that thread exits; otherwise every AI turn
 * would leave its Lua states behind.
 *
 * As in oneTBB, local() is safe to call from any thread at any time. Iterating,
 * combining and clear() must not run while other threads add or drop values.
 */
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace tbb
{

namespace detail
{

/// Values alive in all enumerable_thread_specific objects, for diagnostics
inline std::atomic<long> & ets_live_values()
{
	static std::atomic<long> count{0};
	return count;
}

/// The values of one enumerable_thread_specific, shared with the threads that
/// have one, so that a thread can drop its value on exit even after the
/// enumerable_thread_specific itself is gone.
struct ets_values_base
{
	virtual ~ets_values_base() = default;
	virtual void drop(std::thread::id id) = 0;
};

/// Each thread's list of the objects it holds a value in; destroyed at thread exit
struct ets_thread_exit
{
	std::vector<std::weak_ptr<ets_values_base>> holders;

	void add(const std::shared_ptr<ets_values_base> & values)
	{
		holders.erase(std::remove_if(holders.begin(), holders.end(),
			[](const std::weak_ptr<ets_values_base> & w) { return w.expired(); }), holders.end());
		holders.push_back(values);
	}

	~ets_thread_exit()
	{
		const auto id = std::this_thread::get_id();
		for(auto & weak : holders)
			if(auto values = weak.lock())
				values->drop(id);
	}
};

inline ets_thread_exit & ets_this_thread()
{
	thread_local ets_thread_exit exit;
	return exit;
}

template<typename T>
struct ets_values final : ets_values_base
{
	std::mutex mutex;
	std::unordered_map<std::thread::id, std::unique_ptr<T>> values;

	~ets_values() override
	{
		ets_live_values() -= static_cast<long>(values.size());
	}

	void drop(std::thread::id id) override
	{
		std::unique_ptr<T> gone;
		{
			std::lock_guard<std::mutex> lock(mutex);
			auto it = values.find(id);
			if(it == values.end())
				return;
			gone = std::move(it->second);
			values.erase(it);
		}
		--ets_live_values();
		// gone is destroyed here, outside the lock: a destructor may use other objects of this kind
	}
};

} // namespace detail

template<typename T>
class enumerable_thread_specific
{
	using map_type = std::unordered_map<std::thread::id, std::unique_ptr<T>>;

	template<typename MapIterator, typename Value>
	class basic_iterator
	{
	public:
		using value_type = T;
		using reference = Value &;
		using pointer = Value *;
		using difference_type = std::ptrdiff_t;
		using iterator_category = std::forward_iterator_tag;

		basic_iterator() = default;
		explicit basic_iterator(MapIterator it) : it(it) {}

		reference operator*() const { return *it->second; }
		pointer operator->() const { return it->second.get(); }
		basic_iterator & operator++() { ++it; return *this; }
		basic_iterator operator++(int) { auto copy = *this; ++it; return copy; }
		bool operator==(const basic_iterator & other) const { return it == other.it; }
		bool operator!=(const basic_iterator & other) const { return it != other.it; }

	private:
		MapIterator it;
	};

public:
	using value_type = T;
	using reference = T &;
	using const_reference = const T &;
	using size_type = std::size_t;
	using iterator = basic_iterator<typename map_type::iterator, T>;
	using const_iterator = basic_iterator<typename map_type::const_iterator, const T>;

	enumerable_thread_specific()
		: make([]() { return T(); })
	{
	}

	/// oneTBB initialises new values from an exemplar.
	explicit enumerable_thread_specific(const T & exemplar)
		: make([exemplar]() { return T(exemplar); })
	{
	}

	/// oneTBB initialises new values by calling a factory functor.
	template<typename Finit,
		typename = std::enable_if_t<!std::is_same_v<std::decay_t<Finit>, T>>>
	explicit enumerable_thread_specific(Finit finit)
		: make(std::move(finit))
	{
	}

	enumerable_thread_specific(const enumerable_thread_specific &) = delete;
	enumerable_thread_specific & operator=(const enumerable_thread_specific &) = delete;

	/// The calling thread's value, created on its first call.
	reference local()
	{
		bool exists;
		return local(exists);
	}

	reference local(bool & exists)
	{
		const auto id = std::this_thread::get_id();
		{
			std::lock_guard<std::mutex> lock(slots->mutex);
			auto it = slots->values.find(id);
			if(it != slots->values.end())
			{
				exists = true;
				return *it->second;
			}
		}

		// Created outside the lock: making a value may take a while or use other objects of this kind.
		// Only this thread adds or drops its own value, so nobody else can insert it meanwhile.
		auto value = std::make_unique<T>(make());
		T & result = *value;
		{
			std::lock_guard<std::mutex> lock(slots->mutex);
			slots->values.emplace(id, std::move(value));
		}
		++detail::ets_live_values();
		detail::ets_this_thread().add(slots);
		exists = false;
		return result;
	}

	size_type size() const
	{
		std::lock_guard<std::mutex> lock(slots->mutex);
		return slots->values.size();
	}

	bool empty() const { return size() == 0; }

	void clear()
	{
		map_type gone;
		{
			std::lock_guard<std::mutex> lock(slots->mutex);
			gone.swap(slots->values);
		}
		detail::ets_live_values() -= static_cast<long>(gone.size());
	}

	iterator begin() { return iterator(slots->values.begin()); }
	iterator end() { return iterator(slots->values.end()); }
	const_iterator begin() const { return const_iterator(slots->values.cbegin()); }
	const_iterator end() const { return const_iterator(slots->values.cend()); }

	/// oneTBB folds all per-thread values together; with none it returns a default value.
	template<typename CombineFunc>
	T combine(CombineFunc f)
	{
		auto it = begin();
		if(it == end())
			return T();
		T result = *it;
		for(++it; it != end(); ++it)
			result = f(result, *it);
		return result;
	}

	template<typename CombineBody>
	void combine_each(CombineBody body)
	{
		for(auto & value : *this)
			body(value);
	}

private:
	std::shared_ptr<detail::ets_values<T>> slots = std::make_shared<detail::ets_values<T>>();
	std::function<T()> make;
};

} // namespace tbb

namespace oneapi { namespace tbb = ::tbb; }
