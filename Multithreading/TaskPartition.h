#pragma once
#include <thread>
#include "ThreadSafeQueue.h"
#include <atomic>
#include <future>
#include <iostream>


/**
 *      负责消息的投递处理，以及消息队列的管理
 */
template<typename ClassType,typename QueType>
class ActorSingle
{
    static ClassType& Instance()
    {
        static ClassType instance;
        return instance;
    }

    void PostMsg(const QueType& data)
    {
        mQueue.push(data);
    }
    
protected:
    ActorSingle():mStop(false){}
    
    std::atomic<bool> mStop;    //控制线程是否停止
    threadsafe_queue_ht<QueType> mQueue;    //存储要处理的信息
    std::thread mThread;            //执行任务的线程
};

struct MsgClassA
{
    std::string name;
    friend std::ostream& operator<<(std::ostream& os, const MsgClassA& obj)
    {
        os<<obj.name;
        return os;
    }
};

class ClassA:public ActorSingle<ClassA, MsgClassA>
{
    friend class ActorSingle<ClassA, MsgClassA>;
    
public:
    ~ClassA()
    {
        mStop = true;
        mQueue.NotifyStop();
        mThread.join();
        std::cout<<"ClassA::~ClassA()"<<std::endl;
    }

    void DealMsg(std::shared_ptr<MsgClassA> msg)
    {
        std::cout<<"ClassA dedal msg is :"<<*msg<<std::endl;

        //在这里初始化ClassB(构造函数会初始化内存)，并让ClassB,PostMsg
        //这样就达到了A->B的效果
    }

private:
    ClassA()
    {
        mThread=std::thread([this]()
        {
            while (mStop.load()==false)
            {
                std::shared_ptr<MsgClassA> msg = mQueue.wait_and_pop();
                if (msg==nullptr) continue;

                DealMsg(msg);
            }

            std::cout<<"ClassA Thread Exit :"<<std::endl;
        });
    }
};

// 并行快速排序
template <typename T>
void parallel_quick_sort(std::vector<T>& data, int left, int right, int depth = 0) {
    // 设置递归深度阈值，避免创建过多线程
    constexpr int max_depth = 4;
    
    if (left >= right) return;
    
    // 选择基准值（简单取中间元素）
    T pivot = data[(left + right) / 2];
    int i = left, j = right;
    
    // 分区操作
    while (i <= j) {
        while (data[i] < pivot) ++i;
        while (data[j] > pivot) --j;
        if (i <= j) {
            std::swap(data[i], data[j]);
            ++i; --j;
        }
    }
    
    // 递归排序子区间
    if (depth < max_depth) {
        // 使用异步任务并行处理两个子区间
        auto left_future = std::async(std::launch::async, [&]() {
            parallel_quick_sort(data, left, j, depth + 1);
        });
        
        // 当前线程处理右半部分
        parallel_quick_sort(data, i, right, depth + 1);
        
        // 等待左半部分完成
        left_future.get();
    } else {
        // 超过最大深度，改为串行递归
        parallel_quick_sort(data, left, j, depth + 1);
        parallel_quick_sort(data, i, right, depth + 1);
    }
}
