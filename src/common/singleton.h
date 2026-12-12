#ifndef __INC_SINGLETON_H__
#define __INC_SINGLETON_H__

#include <assert.h>

template <typename T> class singleton 
{ 
	public: 
		static T * ms_singleton;

		singleton()
		{ 
			assert(!ms_singleton);
			// static_cast applies the base->derived pointer adjustment; the former
			// "(T*) 1" offset arithmetic was undefined behaviour (misaligned upcast).
			ms_singleton = static_cast<T*>(this);
		} 

		virtual ~singleton()
		{ 
			assert(ms_singleton);
			ms_singleton = 0; 
		}

		static T & instance()
		{
			assert(ms_singleton);
			return (*ms_singleton);
		}

		static T & Instance()
		{
			assert(ms_singleton);
			return (*ms_singleton);
		}

		static T * instance_ptr()
		{
			return (ms_singleton);
		}
};

template <typename T> T * singleton <T>::ms_singleton = NULL;

#endif
