#include "LockFreeStack.h"
#include "RefCountStack.h"
#include "ThreadPool.h"
#include "ThreadSafeList.h"
#include "ThreadSafeLookUpTable.h"
#include "ThreadSafeStack.h"

int main()
{
	// TestThreadSafeStackWaitable();
	// TestThreadSafeLookUpTable();
	// TestThreadSafeList();
	test_thread_pool();
	return 0;
}