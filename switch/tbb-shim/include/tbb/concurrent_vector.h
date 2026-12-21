/*
 * concurrent_vector.h - sequential drop-in replacement for Intel oneTBB
 *
 * Part of the VCMI Nintendo Switch port.
 *
 * Like oneTBB's, growing the vector never moves its elements: pointers and
 * references to elements stay valid until clear() or destruction. VCMI relies
 * on this (the Nullkiller2 pathfinder keeps raw pointers into its node pool),
 * so this cannot be a plain std::vector, which relocates on growth. Elements
 * live in fixed-size segments that are allocated once and kept across clear().
 */
#pragma once

#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace tbb
{

template<typename T, typename Allocator = std::allocator<T>>
class concurrent_vector
{
	static constexpr std::size_t segmentBytes = 64 * 1024;
	static constexpr std::size_t segmentSize = sizeof(T) >= segmentBytes ? 1 : segmentBytes / sizeof(T);

	template<typename Owner, typename Value>
	class basic_iterator
	{
		Owner * owner = nullptr;
		std::size_t index = 0;

		template<typename, typename> friend class basic_iterator;
		friend class concurrent_vector;

		basic_iterator(Owner * o, std::size_t i) : owner(o), index(i) {}

	public:
		using iterator_category = std::random_access_iterator_tag;
		using value_type = std::remove_const_t<Value>;
		using difference_type = std::ptrdiff_t;
		using pointer = Value *;
		using reference = Value &;

		basic_iterator() = default;

		/// iterator converts to const_iterator
		template<typename O, typename V, typename = std::enable_if_t<std::is_const_v<Value> && !std::is_const_v<V>>>
		basic_iterator(const basic_iterator<O, V> & other) : owner(other.owner), index(other.index) {}

		reference operator*() const { return (*owner)[index]; }
		pointer operator->() const { return std::addressof((*owner)[index]); }
		reference operator[](difference_type n) const { return (*owner)[index + n]; }

		basic_iterator & operator++() { ++index; return *this; }
		basic_iterator operator++(int) { auto copy = *this; ++index; return copy; }
		basic_iterator & operator--() { --index; return *this; }
		basic_iterator operator--(int) { auto copy = *this; --index; return copy; }
		basic_iterator & operator+=(difference_type n) { index += n; return *this; }
		basic_iterator & operator-=(difference_type n) { index -= n; return *this; }
		basic_iterator operator+(difference_type n) const { return basic_iterator(owner, index + n); }
		basic_iterator operator-(difference_type n) const { return basic_iterator(owner, index - n); }
		friend basic_iterator operator+(difference_type n, const basic_iterator & it) { return it + n; }
		difference_type operator-(const basic_iterator & other) const
		{
			return static_cast<difference_type>(index) - static_cast<difference_type>(other.index);
		}

		bool operator==(const basic_iterator & other) const { return index == other.index; }
		bool operator!=(const basic_iterator & other) const { return index != other.index; }
		bool operator<(const basic_iterator & other) const { return index < other.index; }
		bool operator>(const basic_iterator & other) const { return index > other.index; }
		bool operator<=(const basic_iterator & other) const { return index <= other.index; }
		bool operator>=(const basic_iterator & other) const { return index >= other.index; }
	};

public:
	using value_type = T;
	using allocator_type = Allocator;
	using size_type = std::size_t;
	using difference_type = std::ptrdiff_t;
	using reference = T &;
	using const_reference = const T &;
	using iterator = basic_iterator<concurrent_vector, T>;
	using const_iterator = basic_iterator<const concurrent_vector, const T>;

	concurrent_vector() = default;

	concurrent_vector(std::initializer_list<T> init)
	{
		for(const auto & value : init)
			push_back(value);
	}

	concurrent_vector(const concurrent_vector & other)
	{
		for(const auto & value : other)
			push_back(value);
	}

	concurrent_vector(concurrent_vector && other) noexcept
		: segments(std::move(other.segments)), count(other.count)
	{
		other.segments.clear();
		other.count = 0;
	}

	concurrent_vector & operator=(const concurrent_vector & other)
	{
		if(this != &other)
		{
			clear();
			for(const auto & value : other)
				push_back(value);
		}
		return *this;
	}

	concurrent_vector & operator=(concurrent_vector && other) noexcept
	{
		if(this != &other)
		{
			destroyAll();
			segments = std::move(other.segments);
			count = other.count;
			other.segments.clear();
			other.count = 0;
		}
		return *this;
	}

	~concurrent_vector() { destroyAll(); }

	/// oneTBB returns an iterator to the appended element. Matched here.
	iterator push_back(const T & value) { return emplace_back(value); }
	iterator push_back(T && value) { return emplace_back(std::move(value)); }

	template<typename... Args>
	iterator emplace_back(Args &&... args)
	{
		::new(static_cast<void *>(slot(count))) T(std::forward<Args>(args)...);
		return iterator(this, count++);
	}

	/// oneTBB grows the vector by 'delta' default-constructed elements and
	/// returns an iterator to the first new element.
	iterator grow_by(size_type delta)
	{
		size_type first = count;
		for(size_type i = 0; i < delta; ++i)
			emplace_back();
		return iterator(this, first);
	}

	iterator grow_by(size_type delta, const T & value)
	{
		size_type first = count;
		for(size_type i = 0; i < delta; ++i)
			emplace_back(value);
		return iterator(this, first);
	}

	/// oneTBB grows the vector to at least 'n' elements; returns iterator to
	/// the first new element (or end() if no growth occurred).
	iterator grow_to_at_least(size_type n)
	{
		size_type first = count;
		while(count < n)
			emplace_back();
		return iterator(this, first);
	}

	reference operator[](size_type i) { return *element(i); }
	const_reference operator[](size_type i) const { return *element(i); }

	reference at(size_type i)
	{
		if(i >= count)
			throw std::out_of_range("tbb::concurrent_vector::at");
		return *element(i);
	}

	const_reference at(size_type i) const
	{
		if(i >= count)
			throw std::out_of_range("tbb::concurrent_vector::at");
		return *element(i);
	}

	reference front() { return *element(0); }
	const_reference front() const { return *element(0); }
	reference back() { return *element(count - 1); }
	const_reference back() const { return *element(count - 1); }

	size_type size() const { return count; }
	bool empty() const { return count == 0; }

	void reserve(size_type n)
	{
		while(segments.size() * segmentSize < n)
			addSegment();
	}

	void resize(size_type n)
	{
		shrinkTo(n);
		while(count < n)
			emplace_back();
	}

	/// Destroys the elements; the segments are kept for reuse.
	void clear() { shrinkTo(0); }

	iterator begin() { return iterator(this, 0); }
	iterator end() { return iterator(this, count); }
	const_iterator begin() const { return const_iterator(this, 0); }
	const_iterator end() const { return const_iterator(this, count); }
	const_iterator cbegin() const { return begin(); }
	const_iterator cend() const { return end(); }

private:
	using storage_type = std::aligned_storage_t<sizeof(T), alignof(T)>;

	std::vector<std::unique_ptr<storage_type[]>> segments;
	size_type count = 0;

	void shrinkTo(size_type n)
	{
		while(count > n)
			element(--count)->~T();
	}

	void addSegment() { segments.push_back(std::make_unique<storage_type[]>(segmentSize)); }

	T * slot(size_type i)
	{
		while(i / segmentSize >= segments.size())
			addSegment();
		return element(i);
	}

	T * element(size_type i) const
	{
		return std::launder(reinterpret_cast<T *>(&segments[i / segmentSize][i % segmentSize]));
	}

	void destroyAll()
	{
		clear();
		segments.clear();
	}
};

} // namespace tbb

namespace oneapi { namespace tbb = ::tbb; }
