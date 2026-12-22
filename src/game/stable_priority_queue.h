#ifndef STABLE_PRIORITY_QUEUE_H_
#define STABLE_PRIORITY_QUEUE_H_

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

// Priority queue that keeps the insertion order among equal priorities (FIFO), as std::priority_queue
// does not. Compare like std::priority_queue: comp(a, b) == true means a comes out after b.
//
// [5c-11] Binary heap with an insertion counter as tie breaker: push/pop O(log n). Before, every push
// inserted into a sorted vector (std::lower_bound + vector::insert, O(n) moves; ~7,500 elements in the
// event queue of a core). The order of top()/pop() is the same: highest priority first, among equal
// priorities the element pushed first.
template<class T, class Container = std::vector<T>, class Compare = std::less<typename Container::value_type> >
class stable_priority_queue
{
	public:
		typedef typename Container::value_type value_type;
		typedef typename Container::size_type size_type;
		typedef Container container_type;

	protected:
		struct Entry
		{
			value_type	value;
			uint64_t	seq;
		};

		// heap order: "a below b" if a has the lower priority, or the same priority and was pushed later
		struct EntryComp
		{
			Compare comp;
			bool operator () (const Entry & a, const Entry & b) const
			{
				if (comp(a.value, b.value))
					return true;
				if (comp(b.value, a.value))
					return false;
				return a.seq > b.seq;
			}
		};

		std::vector<Entry> c;
		EntryComp comp;
		uint64_t m_seq = 0;

	public:
		explicit stable_priority_queue( const Compare& cp = Compare(), const Container& cc = Container() )
		{
			comp.comp = cp;
			for (const value_type & x : cc)
				push(x);
		}

		bool empty() const { return c.empty(); }
		size_type size() const { return c.size(); }
		const value_type& top() const { return c.front().value; }

		void pop()
		{
			std::pop_heap(c.begin(), c.end(), comp);
			c.pop_back();
		}

		void push( const value_type& x)
		{
			c.push_back(Entry{ x, m_seq++ });
			std::push_heap(c.begin(), c.end(), comp);
		}
};

#endif /* STABLE_PRIORITY_QUEUE_H_ */
