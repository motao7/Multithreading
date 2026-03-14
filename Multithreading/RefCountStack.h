#pragma once
#include <cassert>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include "atomic"

using namespace std;

template<typename ValueType>
class RefCountStack
{
public:
    void Push(const ValueType& value)
    {
        CountedNodePtr newNodePtr;
        newNodePtr.mPtr=new CountNode(value);
        newNodePtr.mExternalCount=1;
        //如果修改成功则使用memory_order_release内存顺序，
        //否则就用memory_order_relaxed内存顺序。因为失败会进行重试，所以什么内存序都可以
        do
        {
            newNodePtr.mPtr->mNext=mHead.load(memory_order_acquire);
        }while (!mHead.compare_exchange_weak(newNodePtr.mPtr->mNext,newNodePtr,memory_order_release,memory_order_relaxed));
    }

    std::shared_ptr<ValueType> Pop()
    {
        CountedNodePtr oldHead=mHead.load(memory_order_acquire);
        while (true)
        {
            IncreaseHeadCount(oldHead);
            CountNode* NodePtr=oldHead.mPtr;
            if (!NodePtr) return nullptr;

            //如果本线程抢先完成Head的更新---mHead同步数据的工作会在IncreaseHeadCount完成这里最宽松就行
            if (mHead.compare_exchange_strong(oldHead,NodePtr->mNext,memory_order_relaxed))
            {
                std::shared_ptr<ValueType> result;
                result.swap(NodePtr->mData);
                //没有其他线程使用该节点删除节点
                const int countIncrease=oldHead.mExternalCount-2;
                //4.
                if (NodePtr->mInternalCount.fetch_add(countIncrease,memory_order_release)==-countIncrease)
                {
                    delete NodePtr;
                }
                
                return result;
            }
            //5.与4处构成同步，保证在deleteNodePtr前完成数据的swap
            else if (NodePtr->mInternalCount.fetch_sub(1,memory_order_relaxed)==1)
            {
                NodePtr->mInternalCount.load(memory_order_acquire);
                delete NodePtr;
            }
        }
    }
    
private:
    struct CountNode;
    //带外部引用计数的头指针更新
    struct CountedNodePtr
    {
        int mExternalCount;
        CountNode* mPtr;
    };
    
    struct CountNode
    {
        std::shared_ptr<ValueType> mData;
        std::atomic<int> mInternalCount;
        CountedNodePtr mNext;
        CountNode(const ValueType& value):mData(std::make_shared<ValueType>(value)),mInternalCount(0){}
    };

    std::atomic<CountedNodePtr> mHead;

    void IncreaseHeadCount(CountedNodePtr& oldCounter)
    {
      CountedNodePtr newCounter;
        //因为pop操作比如第1处代码，以至于后面的操作会用到ptr->data数据，所以必须要让push操作和pop操作达到同步关系，
        //才能保证push的data数据对pop操作可见
      do
      {
          newCounter=oldCounter;
          ++newCounter.mExternalCount;
      }
      while (!mHead.compare_exchange_weak(oldCounter,newCounter,memory_order_acquire,memory_order_relaxed));
        oldCounter.mExternalCount=newCounter.mExternalCount;
    }
};

inline void TestRefCountStack() {
    RefCountStack<int>  ref_count_stack;
    std::set<int>  rmv_set;
    std::mutex set_mtx;
    std::thread t1([&]() {
        for (int i = 0; i < 200; i++) {
            ref_count_stack.Push(i);
            std::cout << "push data " << i << " success!" << std::endl;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        });
    std::thread t2([&]() {
        for (int i = 0; i < 100;) {
            auto head = ref_count_stack.Pop();
            if (!head) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            std::lock_guard<std::mutex> lock(set_mtx);
            rmv_set.insert(*head);
            std::cout << "pop data " << *head << " success!" << std::endl;
            i++;
        }
        });
    std::thread t3([&]() {
        for (int i = 0; i < 100;) {
            auto head = ref_count_stack.Pop();
            if (!head) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            std::lock_guard<std::mutex> lock(set_mtx);
            rmv_set.insert(*head);
            std::cout << "pop data " << *head << " success!" << std::endl;
            i++;
        }
        });
    t1.join();
    t2.join();
    t3.join();
    assert(rmv_set.size() == 200);
}