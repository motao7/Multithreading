#pragma once
#include <chrono>
#include <future>
#include <iostream>
#include <queue>

class NoneCopy
{
public:
    ~NoneCopy(){};
    
protected:
    NoneCopy(){};

private:
    //如果基类拷贝构造删除，子类实现拷贝构造报错
    NoneCopy(const NoneCopy&)=delete;
    NoneCopy& operator=(const NoneCopy&)=delete;
};

class ThreadPool:NoneCopy
{
public:
    ~ThreadPool()
    {
        Stop();
    }

    static ThreadPool& GetInstance()
    {
        static ThreadPool instance;
        return instance;
    }

    //涉及讲任意函数变为void()类型的方法---通过std::bind和lamada
    template<typename F,typename... Args>
    auto commit(F&& f,Args&&... args)
    {
        //对于f使用std::forward，因为成员函数有左值调用版本或者右值调用版本
        using RetType=decltype(std::forward<F>(f)(std::forward<Args>(args)...));
        if (mStop.load()) return std::future<RetType>{};

        auto task=std::make_shared<std::packaged_task<RetType()>>(std::bind(std::forward<F>(f), std::forward<Args>(args)...));
        
        {
            std::lock_guard<std::mutex> lg(mTaskQueueMutex);
            mTaskQueue.emplace([task](){(*task)();});
        }
        std::future<RetType> ret=task->get_future();
        mConditionVar.notify_one();
        return ret;
    }

private:
    ThreadPool(unsigned int num=std::thread::hardware_concurrency())
        :mStop(false)
    {
        if (num<=1)mThreadNum=2;
        else mThreadNum=num;

        Start();
    }

    void Start()
    {
        for (int i=0;i<mThreadNum;++i)
        {
            mPool.emplace_back([this]()
            {
                while (!this->mStop)
                {
                    Task task;
                    
                    {
                        std::unique_lock<std::mutex> lock(mTaskQueueMutex);
                        //没有任务线程等待休眠
                        this->mConditionVar.wait(lock,[this]
                        {
                            return this->mStop||!this->mTaskQueue.empty();
                        });

                        if (this->mTaskQueue.empty()) return;

                        task=std::move(this->mTaskQueue.front());
                        this->mTaskQueue.pop();
                    }

                    --this->mThreadNum;
                    task();
                    ++this->mThreadNum;
                }
            });
        }
    }

    void Stop()
    {
        mStop.store(true);
        mConditionVar.notify_all();
        for (auto& td:mPool)
        {
            if (td.joinable())
            {
                td.join();
            }
        }
    }
    
    using Task=std::packaged_task<void()>;
    std::atomic_int mThreadNum;
    std::queue<Task> mTaskQueue;
    std::vector<std::thread> mPool;
    std::atomic_bool mStop;
    std::mutex mTaskQueueMutex;
    std::condition_variable mConditionVar;
};

// 测试函数1：普通函数
inline int add(int a, int b) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100)); // 模拟耗时操作
    return a + b;
}

// 测试函数2：lambda表达式
inline auto multiply = [](double a, double b) {
    return a * b;
};

// 测试函数3：成员函数
class Calculator {
public:
    int subtract(int a, int b) const {
        return a - b;
    }

    static int divide(int a, int b) {
        if(b == 0) throw std::runtime_error("Division by zero");
        return a / b;
    }
};

// 测试函数4：void函数
inline void print_hello() {
    std::cout << "Hello from thread " << std::this_thread::get_id() << std::endl;
}

inline void test_thread_pool() {
    ThreadPool& pool = ThreadPool::GetInstance();
    
    // 测试1：基本功能测试
    std::cout << "=== Basic Function Test ===" << std::endl;
    auto future1 = pool.commit(add, 2, 3);
    auto future2 = pool.commit(multiply, 2.5, 4.0);
    
    Calculator calc;
    // auto future3 = pool.commit(Calculator::subtract,10, 4);
    auto future4 = pool.commit(Calculator::divide, 20, 5);
    
    std::cout << "add(2,3) = " << future1.get() << std::endl;
    std::cout << "multiply(2.5,4.0) = " << future2.get() << std::endl;
    // std::cout << "subtract(10,4) = " << future3.get() << std::endl;
    std::cout << "divide(20,5) = " << future4.get() << std::endl;
    
    // 测试2：并发测试
    std::cout << "\n=== Concurrency Test ===" << std::endl;
    std::vector<std::future<void>> futures;
    for(int i = 0; i < 10; ++i) {
        futures.emplace_back(pool.commit(print_hello));
    }
    
    // 等待所有任务完成
    for(auto& f : futures) {
        f.get();
    }
    
    // 测试3：异常测试
    std::cout << "\n=== Exception Test ===" << std::endl;
    try {
        auto future5 = pool.commit(Calculator::divide, 20, 0);
        std::cout << "divide(20,0) = " << future5.get() << std::endl;
    } catch(const std::exception& e) {
        std::cout << "Caught exception: " << e.what() << std::endl;
    }
    
    // 测试4：性能测试
    std::cout << "\n=== Performance Test ===" << std::endl;
    auto start = std::chrono::high_resolution_clock::now();
    
    std::vector<std::future<int>> fib_futures;
    for(int i = 0; i < 10; ++i) {
        fib_futures.emplace_back(pool.commit([](int n) {
            if(n <= 1) return n;
            int a = 0, b = 1;
            for(int i = 2; i <= n; ++i) {
                int c = a + b;
                a = b;
                b = c;
            }
            return b;
        }, i));
    }
    
    for(auto& f : fib_futures) {
        std::cout << f.get() << " ";
    }
    std::cout << std::endl;
    
    auto end = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double> elapsed = end - start;
    std::cout << "Elapsed time: " << elapsed.count() << "s\n";
}
