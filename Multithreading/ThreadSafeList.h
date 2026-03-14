#pragma once
#include <iostream>
#include <mutex>
#include <set>
#include <shared_mutex>

template<typename ValueType>
class ThreadSafeList
{
public:
    struct Node
    {
        std::shared_mutex mSharedMutex;
        std::unique_ptr<Node> mNext=nullptr;
        std::shared_ptr<ValueType> mValue=nullptr;

        Node() = default;
        Node(const ValueType& value):mValue(std::make_shared<ValueType>(value)){}
    };

    ThreadSafeList()= default;

    //为了满足多线程情况，释放资源时必须保证对应节点上锁，让其他线程无法访问
    ~ThreadSafeList()
    {
        RemoveIf([](const ValueType& n){return true;});
    }

    void PushFront(const ValueType& value)
    {
        std::unique_ptr<Node> newNode = std::make_unique<Node>(value);
        std::unique_lock<std::shared_mutex> lock(mHead.mSharedMutex);
        newNode->mNext=std::move(mHead.mNext);
        mHead.mNext=std::move(newNode);
        if (mHead.mNext->mNext==nullptr)
        {
            std::lock_guard<std::mutex> lastPtrLock(mLastNodePtrMutex);
            mLastNodePtr=mHead.mNext.get();
        }
    }

    //Remove先加Node mutex 然后加lastPtr mutex。。。先NodeMutex 然后lastPtr
    void PushBack(const ValueType& value)
    {
        std::unique_ptr<Node> newNode = std::make_unique<Node>(value);

        //// 加锁/释放锁会强制刷新CPU缓存，这里没有对lastPtrLockMutex加锁就调用了mLastNodePtr，可能获取的是旧值
        // std::unique_lock<std::shared_mutex> lock(mLastNodePtr->mSharedMutex,std::adopt_ lock);
        // std::lock_guard<std::mutex> lastPtrLock(mLastNodePtrMutex,std::adopt_lock);
        
        std::lock(mLastNodePtr->mSharedMutex,mLastNodePtrMutex);
        std::unique_lock<std::shared_mutex> lock(mLastNodePtr->mSharedMutex,std::adopt_lock);
        std::lock_guard<std::mutex> lastPtrLock(mLastNodePtrMutex,std::adopt_lock);

        mLastNodePtr->mNext=std::move(newNode);
        mLastNodePtr=mLastNodePtr->mNext.get();
    }

    //Pridicate理应为纯函数，只检测不修改数据
    template<typename Pridicate>
    std::shared_ptr<ValueType> FindFirstIf(Pridicate p)
    {
        Node* current=&mHead;
        std::shared_lock<std::shared_mutex> curLock(mHead.mSharedMutex);

        while (Node* next = current->mNext.get())
        {
            //精髓---到达下一个节点后就可以释放上一个节点的锁了
            std::shared_lock<std::shared_mutex> nextLock(next->mSharedMutex);
            curLock.unlock();
            
            if (p(*next->mValue))
            {
                return next->mValue;
            }
            current=next;
            curLock=std::move(nextLock);
        }
        
        return nullptr;
    }
    
    //遍历整个链表，满足谓词的节点删除
    template<typename Pridicate>
    void RemoveIf(Pridicate p)
    {
        Node* current=&mHead;
        std::unique_lock<std::shared_mutex> lock(mHead.mSharedMutex);

        while (Node* next = current->mNext.get())
        {
            std::unique_lock<std::shared_mutex> nextLock(next->mSharedMutex);
            if (p(*next->mValue))
            {
                //将current->mNext(std::unique_ptr)的所有权转交给old_next，old_next为局部变量，出作用域后自动删除
                std::unique_ptr<Node> old_next=std::move(current->mNext);
                current->mNext=std::move(next->mNext);
                if (current->mNext==nullptr)
                {
                    std::lock_guard<std::mutex> lastPtrLock(mLastNodePtrMutex);
                    mLastNodePtr=current;
                }
                nextLock.unlock();
            }
            else
            {
                current=next;
                lock.unlock();
                lock=std::move(nextLock);
            }
        }
    }

    template<typename Pridicate>
    bool RemoveFirst(Pridicate p)
    {
        Node* current=&mHead;
        std::unique_lock<std::shared_mutex> lock(mHead.mSharedMutex);

        while (Node* next = current->mNext.get())
        {
            std::unique_lock<std::shared_mutex> nextLock(next->mSharedMutex);
            if (p(*next->mValue))
            {
                //将current->mNext(std::unique_ptr)的所有权转交给old_next，old_next为局部变量，出作用域后自动删除
                std::unique_ptr<Node> old_next=std::move(current->mNext);
                current->mNext=std::move(next->mNext);
                if (current->mNext==nullptr)
                {
                    std::lock_guard<std::mutex> lastPtrLock(mLastNodePtrMutex);
                    mLastNodePtr=current;
                }
                nextLock.unlock();
                return true;
            }
            else
            {
                current=next;
                lock.unlock();
                lock=std::move(nextLock);
            }
        }
        return false;
    }

    //而Function不是纯函数，有可能修改数据
    template<typename Function>
    void ForEach(Function func)
    {
        Node* current=&mHead;
        std::unique_lock<std::shared_mutex> lock(mHead.mSharedMutex);

        while (Node* next = current->mNext.get())
        {
            std::unique_lock<std::shared_mutex> nextLock(next->mSharedMutex);
            lock.unlock();
            
            func(*next->mValue);
            current=next;
            lock=std::move(nextLock);
        }
    }
    
private:
    Node mHead;
    Node* mLastNodePtr=&mHead;
    std::mutex mLastNodePtrMutex;
};

inline void TestThreadSafeList()
{
    ThreadSafeList<int> list;
    std::set<int> removeSet;
    
    std::thread t1([&]()
    {
        for (int i=0; i<1000; i++)
        {
            list.PushFront(i);
        }
    });

    std::thread t2([&]()
{
    for (int i=1000; i<2000; i++)
    {
        list.PushBack(i);
    }
});

    // std::thread t3([&]()
    // {
    //     for (int i=0; i<2000;)
    //     {
    //         const bool result=list.RemoveFirst([&](const int NodeVlue)
    //         {
    //             return NodeVlue==i;
    //         });
    //
    //         if (!result)
    //         {
    //             continue;
    //         }
    //
    //         removeSet.insert(i);
    //         i++;
    //     }   
    // });

    t1.join();
    t2.join();
    // t3.join();

    for (const auto i:removeSet)
    {
        std::cout << i << std::endl;
    }

    std::cout << "Begin For Each" << std::endl;
    list.ForEach([&](const int NodeVlue)
    {
        std::cout << NodeVlue << std::endl;
    });
    std::cout << "End For Each" << std::endl;
}
