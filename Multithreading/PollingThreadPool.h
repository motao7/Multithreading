#pragma once
#include <atomic>
#include <functional>
#include "ThreadSafeQueue.h"
#include "JoinThread.h"

//类型擦除，讲类型信息隐藏在ImplType中(通过FunctionWarpper构造函数里参数自动推导函数模板参数实现)
class FunctionWarpper
{
    struct ImplBase
    {
        void Call();
    };
private:
    //类型擦除---mImp指向的实际上任意类型的ImplType
    std::unique_ptr<ImplBase> mImp;
    
public:
    template<typename Func>
    FunctionWarpper(Func&& f)

    //Call桥接模式
    void operator()()
    {
        mImp->Call();
    }
};

/**
 *      循环检查任务队列，对CPU占用高(轮询)，响应延迟低(无唤醒延迟)
 *      适用于高频短任务，实时对延迟要求高的场景
 */
class PollingThreadPool
{
public:
    static PollingThreadPool& GetInstance()
    {
        static PollingThreadPool instance;
        return instance;
    }

    ~PollingThreadPool()
    {
        mDone = true;
        for (auto& mThread : mThreads)
        {
            mThread.join();
        }
    }

    template <typename Func>
    void Commit(Func f)
    {
        mWorkQueue.push(std::function<void()>(f));
    }
    
private:
    void WorkerThread()
    {
        while (!mDone)
        {
            std::function<void()> task;
            if (mWorkQueue.try_pop(task))
            {
                task();
            }
            else
            {
                //提示操作系统说该线程可以让出CPU，多核此操作也奏效，多核的每一个核都看作一个CPU当需要运行的线程特别多时，一个核心可能管理多个线程
                std::this_thread::yield();
            }
        }
    }

    PollingThreadPool():mDone(false),mJoiner(mThreads)
    {
        const unsigned int numThreads = std::thread::hardware_concurrency();
        try
        {
            for (unsigned int i=0; i<numThreads; ++i)
            {
                mThreads.emplace_back(&PollingThreadPool::WorkerThread, this);
            }
        }
        catch (...)
        {
            mDone = true;
            throw;
        }
    }
    
    std::atomic_bool mDone;
    threadsafe_queue<std::function<void()>> mWorkQueue;
    std::vector<std::thread> mThreads;
    JoinThreads mJoiner;
};
