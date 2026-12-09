#pragma once

// The parallel loops the deformer uses: Intel TBB's, which Maya ships, or,
// with NYCOL_NO_TBB defined (hosts without TBB, such as Aztek), the same three
// names over std::thread. Only what CollisionDeformer.cpp calls is provided.

#ifndef NYCOL_NO_TBB

#include <tbb/blocked_range.h>
#include <tbb/parallel_for.h>
#include <tbb/parallel_reduce.h>

#else

#include <algorithm>
#include <cstddef>
#include <thread>
#include <vector>

namespace tbb
{
	template <class T>
	class blocked_range
	{
	public:
		blocked_range(T begin, T end, std::size_t grain = 1)
			: begin_(begin), end_(end), grain_(grain > 0 ? grain : 1) {}
		T begin() const { return begin_; }
		T end() const { return end_; }
		std::size_t grainsize() const { return grain_; }

	private:
		T begin_;
		T end_;
		std::size_t grain_;
	};

	namespace detail
	{
		// The range cut into at most one chunk a hardware thread, none
		// smaller than the grain; one chunk runs on the calling thread.
		template <class T>
		std::vector<blocked_range<T>> chunks(const blocked_range<T>& range)
		{
			std::vector<blocked_range<T>> out;
			if (range.end() <= range.begin())
				return out;
			const std::size_t size = (std::size_t)(range.end() - range.begin());
			const std::size_t threads = std::max<std::size_t>(1, std::thread::hardware_concurrency());
			const std::size_t count = std::max<std::size_t>(1, std::min(threads, size / range.grainsize()));
			const std::size_t step = (size + count - 1) / count;
			for (std::size_t start = 0; start < size; start += step)
			{
				const std::size_t stop = std::min(size, start + step);
				out.emplace_back(range.begin() + (T)start, range.begin() + (T)stop, range.grainsize());
			}
			return out;
		}
	}

	template <class T, class Body>
	void parallel_for(const blocked_range<T>& range, const Body& body)
	{
		const std::vector<blocked_range<T>> parts = detail::chunks(range);
		if (parts.size() <= 1)
		{
			if (!parts.empty())
				body(parts[0]);
			return;
		}
		std::vector<std::thread> workers;
		workers.reserve(parts.size() - 1);
		for (std::size_t i = 1; i < parts.size(); i++)
			workers.emplace_back([&body, &parts, i]() { body(parts[i]); });
		body(parts[0]);
		for (std::thread& worker : workers)
			worker.join();
	}

	template <class T, class Value, class Body, class Join>
	Value parallel_reduce(const blocked_range<T>& range, const Value& identity, const Body& body,
		const Join& join)
	{
		const std::vector<blocked_range<T>> parts = detail::chunks(range);
		if (parts.empty())
			return identity;
		if (parts.size() == 1)
			return body(parts[0], identity);
		std::vector<Value> results(parts.size(), identity);
		std::vector<std::thread> workers;
		workers.reserve(parts.size() - 1);
		for (std::size_t i = 1; i < parts.size(); i++)
			workers.emplace_back([&body, &parts, &results, &identity, i]() { results[i] = body(parts[i], identity); });
		results[0] = body(parts[0], identity);
		for (std::thread& worker : workers)
			worker.join();
		Value total = results[0];
		for (std::size_t i = 1; i < results.size(); i++)
			total = join(total, results[i]);
		return total;
	}
}

#endif
