/*
 * concurrent_hash_map.h - sequential drop-in replacement for Intel oneTBB
 *
 * Part of the VCMI Nintendo Switch port. Backed by std::unordered_map.
 *
 * TBB's algorithms run sequentially here, but the game itself is not single-
 * threaded: the GUI, network, server and AI threads share the game state, and
 * VCMI relies on this map being thread-safe (CBonusSystemNode fills its bonus
 * cache from any thread holding a shared game state lock). One reader/writer
 * lock per map stands in for oneTBB's per-element locks: a const_accessor holds
 * it shared, an accessor exclusively, until it is released or destroyed. A
 * thread must not use a map while it holds an accessor of the same map, except
 * through erase(accessor).
 *
 * The HashCompare type follows the oneTBB convention: it provides hash(key) and
 * equal(a, b). VCMI uses two flavours:
 *   - static members (CBonusSystemNode::HashStringCompare), and
 *   - a functor data member + non-static equal (ObjectInstanceIDHash).
 * Calling them through an instance (hc.hash(k), hc.equal(a, b)) works for both.
 */
#pragma once

#include <cstddef>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <utility>

namespace tbb
{

/// Default hash/compare used when a call site omits the third template
/// argument. Mirrors tbb::tbb_hash_compare.
template<typename Key>
struct tbb_hash_compare
{
	static std::size_t hash(const Key & k)
	{
		return std::hash<Key>()(k);
	}
	static bool equal(const Key & a, const Key & b)
	{
		return a == b;
	}
};

template<typename Key, typename T, typename HashCompare = tbb_hash_compare<Key>>
class concurrent_hash_map
{
	// Adapt a oneTBB-style HashCompare (hash/equal) to the std::unordered_map
	// Hash and KeyEqual requirements.
	struct HasherAdapter
	{
		HashCompare hc;
		std::size_t operator()(const Key & k) const { return hc.hash(k); }
	};
	struct EqualAdapter
	{
		HashCompare hc;
		bool operator()(const Key & a, const Key & b) const { return hc.equal(a, b); }
	};

	using map_type = std::unordered_map<Key, T, HasherAdapter, EqualAdapter>;

public:
	using key_type = Key;
	using mapped_type = T;
	using value_type = std::pair<const Key, T>;
	using size_type = std::size_t;
	using iterator = typename map_type::iterator;
	using const_iterator = typename map_type::const_iterator;

	concurrent_hash_map() = default;

	concurrent_hash_map(const concurrent_hash_map & other)
	{
		std::shared_lock lock(other.myMutex);
		myMap = other.myMap;
	}

	concurrent_hash_map & operator=(const concurrent_hash_map & other)
	{
		if(this != &other)
		{
			std::scoped_lock lock(myMutex, other.myMutex);
			myMap = other.myMap;
		}
		return *this;
	}

	// --- RAII access handles -------------------------------------------------
	// A bound handle points at the element and holds the map's lock: shared for
	// const_accessor, exclusive for accessor (or for a const_accessor bound by
	// insert, which needs the exclusive lock to insert).

	class const_accessor
	{
	public:
		using value_type = const std::pair<const Key, T>;

		const_accessor() = default;
		const_accessor(const const_accessor &) = delete;
		const_accessor & operator=(const const_accessor &) = delete;
		~const_accessor() { release(); }

		bool empty() const { return myEntry == nullptr; }

		void release()
		{
			myEntry = nullptr;
			if(mySharedLock.owns_lock())
				mySharedLock.unlock();
			if(myUniqueLock.owns_lock())
				myUniqueLock.unlock();
		}

		const value_type & operator*() const { return *myEntry; }
		const value_type * operator->() const { return myEntry; }

	protected:
		friend class concurrent_hash_map;
		std::pair<const Key, T> * myEntry = nullptr;
		std::shared_lock<std::shared_mutex> mySharedLock;
		std::unique_lock<std::shared_mutex> myUniqueLock;
	};

	class accessor : public const_accessor
	{
	public:
		using value_type = std::pair<const Key, T>;

		value_type & operator*() const { return *this->myEntry; }
		value_type * operator->() const { return this->myEntry; }
	};

	// --- lookups -------------------------------------------------------------
	// A handle that finds nothing holds no lock.

	bool find(const_accessor & result, const Key & key) const
	{
		result.release();
		std::shared_lock lock(myMutex);
		auto it = myMap.find(key);
		if(it == myMap.end())
			return false;
		result.myEntry = const_cast<std::pair<const Key, T> *>(&(*it));
		result.mySharedLock = std::move(lock);
		return true;
	}

	bool find(accessor & result, const Key & key)
	{
		result.release();
		std::unique_lock lock(myMutex);
		auto it = myMap.find(key);
		if(it == myMap.end())
			return false;
		result.myEntry = &(*it);
		result.myUniqueLock = std::move(lock);
		return true;
	}

	// --- insertions ----------------------------------------------------------
	// oneTBB's insert returns true if a NEW element was created (false if the
	// key already existed); the accessor always ends up bound to the element.

	bool insert(const_accessor & result, const Key & key)
	{
		result.release();
		std::unique_lock lock(myMutex);
		auto res = myMap.emplace(key, T());
		result.myEntry = &(*res.first);
		result.myUniqueLock = std::move(lock);
		return res.second;
	}

	bool insert(const_accessor & result, const value_type & value)
	{
		result.release();
		std::unique_lock lock(myMutex);
		auto res = myMap.insert(value);
		result.myEntry = &(*res.first);
		result.myUniqueLock = std::move(lock);
		return res.second;
	}

	bool insert(const value_type & value)
	{
		std::unique_lock lock(myMutex);
		return myMap.insert(value).second;
	}

	template<typename... Args>
	bool emplace(Args &&... args)
	{
		std::unique_lock lock(myMutex);
		return myMap.emplace(std::forward<Args>(args)...).second;
	}

	// --- erasures ------------------------------------------------------------

	bool erase(const Key & key)
	{
		std::unique_lock lock(myMutex);
		return myMap.erase(key) != 0;
	}

	/// Erases the element the handle is bound to and releases the handle.
	bool erase(const_accessor & item_accessor)
	{
		if(item_accessor.empty())
			return false;
		if(item_accessor.myUniqueLock.owns_lock())
		{
			bool erased = myMap.erase(item_accessor->first) != 0;
			item_accessor.release();
			return erased;
		}
		Key key = item_accessor->first;
		item_accessor.release();
		return erase(key);
	}

	// --- queries -------------------------------------------------------------

	size_type count(const Key & key) const
	{
		std::shared_lock lock(myMutex);
		return myMap.count(key);
	}

	size_type size() const
	{
		std::shared_lock lock(myMutex);
		return myMap.size();
	}

	bool empty() const
	{
		std::shared_lock lock(myMutex);
		return myMap.empty();
	}

	void clear()
	{
		std::unique_lock lock(myMutex);
		myMap.clear();
	}

	// Iteration is not thread-safe, as in oneTBB.
	iterator begin() { return myMap.begin(); }
	iterator end() { return myMap.end(); }
	const_iterator begin() const { return myMap.begin(); }
	const_iterator end() const { return myMap.end(); }

private:
	mutable std::shared_mutex myMutex;
	map_type myMap;
};

} // namespace tbb

namespace oneapi { namespace tbb = ::tbb; }
