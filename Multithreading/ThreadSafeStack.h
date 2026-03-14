#pragma once
#include <exception>
#include <mutex>
#include <stack>
#include <condition_variable>

struct EmptyStack :std::exception
{
	const char* what() const throw() override;
};

template<typename T>
class ThreadSafeStack
{
	ThreadSafeStack(){}

	ThreadSafeStack(const ThreadSafeStack& other)
	{
		std::lock_guard<std::mutex> lock(other.mMutex);
		mData = other.mData;
	}

	ThreadSafeStack& operator=(const ThreadSafeStack&) = delete;

	void Push(T NewValue)
	{
		std::lock_guard<std::mutex> lock(mMutex);
		mData.push(std::move(NewValue));
	}

	std::shared_ptr<T> Pop()
	{
		std::lock_guard<std::mutex> lock(mMutex);
		if (mData.empty()) throw EmptyStack();

		const std::shared_ptr<T> res = std::make_shared<T>(std::move(mData.top()));
		mData.pop();
		return res;
	}

	bool empty()
	{
		std::lock_guard<std::mutex> lock(mMutex);
		return mData.empty();
	}

private:
	std::stack<T> mData;
	std::mutex mMutex;
};

template<typename T>
class ThreadSafeStackWaitable
{
public:
	ThreadSafeStackWaitable() {}

	ThreadSafeStackWaitable(const ThreadSafeStackWaitable& other)
	{
		std::lock_guard<std::mutex> lock(other.mMutex);
		mData = other.mData;
	}

	ThreadSafeStackWaitable& operator=(const ThreadSafeStackWaitable&) = delete;

	void Push(T NewValue)
	{
		std::lock_guard<std::mutex> lock(mMutex);
		mData.push(std::move(NewValue));
		cv.notify_one();
	}

	std::shared_ptr<T> WaitAndPop()
	{
		std::unique_lock<std::mutex> lock(mMutex);
		
		cv.wait(lock, [this]() { return !mData.empty(); });
							
		const std::shared_ptr<T> res = std::make_shared<T>(std::move(mData.top()));
		mData.pop();
		return res;
	}

	bool empty()
	{
		std::lock_guard<std::mutex> lock(mMutex);
		return mData.empty();
	}

private:
	std::stack<T> mData;
	std::mutex mMutex;
	std::condition_variable cv;
};

static void TestThreadSafeStackWaitable()
{
	ThreadSafeStackWaitable<int> stack;
	std::atomic<int> PopCount = 0;

	std::thread t1([&]()
		{
			while (PopCount != 100)
			{
				printf("t1 : %d\n", *(stack.WaitAndPop()));
				PopCount.fetch_add(1);
			}
		});

	std::thread t2([&]()
		{
			while (PopCount!=100)
			{
				printf("t2 : %d\n", *(stack.WaitAndPop()));
				PopCount.fetch_add(1);
			}
		});

	std::thread t3([&]()
		{
			for (int i = 0l; i < 100; i++)
			{
				stack.Push(i);
			}


		});

	t1.join();
	t2.join();
	t3.join();
}

