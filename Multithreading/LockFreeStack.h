#pragma once
#include <array>
#include <atomic>
#include <cassert>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

//如果有线程使用它，就将他标记为正在使用，那么这个节点的指针就是风险指针，也就是不能被其他线程删除。
#define MAXHAZARDPOINTERNUM 1000

struct HazardPointer
{
    std::atomic<std::thread::id> mThreadId;
    std::atomic<void*> mPointer;
};

inline std::array<HazardPointer,MAXHAZARDPOINTERNUM> HazardPointers;


/**
 *      构造时抢占一个未被其他线程使用的风险指针
 *      析构时接触对抢占到的风险指针的引用
 */
class HazardPointerOwner
{
public:
    HazardPointerOwner()
    {
        std::thread::id oldId;      //默认构造id为空
        for (unsigned int i = 0; i < MAXHAZARDPOINTERNUM; ++i)
        {
            //抢占未被其他线程使用的HazardPointer
            if (HazardPointers[i].mThreadId.compare_exchange_strong(oldId,std::this_thread::get_id()))
            {
                mHazardPointer=&HazardPointers[i];
                break;
            }
        }

        if (!mHazardPointer)
        {
            throw std::runtime_error("No hazard pointer found");
        }
    }

    //该线程不在使用此mHazardPointer，删除对该mHazardPointer引用
    ~HazardPointerOwner()
    {
        mHazardPointer->mPointer.store(nullptr);
        mHazardPointer->mThreadId.store(std::thread::id());
    }

    std::atomic<void*>& GetPointer() const
    {
        return mHazardPointer->mPointer;
    }

private:
    HazardPointer* mHazardPointer = nullptr;
};

//不涉及资源竞争，检查指针p所指向内容是否被风险指针引用
inline bool OutStandingHazardPointerFor(const void* p) 
{
    for (int i=0; i < MAXHAZARDPOINTERNUM; ++i)
    {
        if (HazardPointers[i].mPointer.load() == p) return true;
    }
    return false;
}

//线程创建本线程唯一的HazardPointerOwner，
inline std::atomic<void*>& GetHazardPointerForCurrentThread()
{
    thread_local static HazardPointerOwner hazardPointerOwner;
    return hazardPointerOwner.GetPointer();
}


template<typename ValueType>
class LockFreeStack
{
public:
    struct Node
    {
        std::shared_ptr<ValueType> mValue;
        Node* mNext;

        Node(const ValueType& value): mValue(std::make_shared<ValueType>(value)), mNext(nullptr){}
    };

    struct DataToReclaim
    {
        Node* mValue;
        std::function<void(Node*)> mDeleter=nullptr;
        DataToReclaim* mNext;
        
        explicit DataToReclaim(Node* p): mValue(p), mNext(nullptr)
        {
        }
        
        ~DataToReclaim()
        {
            delete mValue;
        }
    };

    void Push(const ValueType& value)
    {
        auto newNode = new Node(value);
        do
        {
            newNode->mNext = mHead;
        }
        while (!mHead.compare_exchange_weak(newNode->mNext, newNode));
    }
    
    // std::shared_ptr<ValueType>  Pop()
    // {
    //     ++mNumOfThreadsInPop;
    //     Node* oldHead=nullptr;
    //     do
    //     {
    //         oldHead = mHead.load();
    //         if (oldHead == nullptr)
    //         {
    //             --mNumOfThreadsInPop;
    //             return nullptr;
    //         }
    //     }while (!mHead.compare_exchange_weak(oldHead, oldHead->mNext));
    //
    //     std::shared_ptr<ValueType> result;
    //     if (oldHead)
    //     {
    //         //只要有可能，就回收已删除的节点数据
    //         result.swap(oldHead->mValue);
    //     }
    //     TryReclaim(oldHead);
    //     return result;
    // }

    std::shared_ptr<ValueType>  Pop()
    {
        std::atomic<void*>& hazardPtr=GetHazardPointerForCurrentThread();
        Node* oldHead=mHead.load();
        do
        {
            Node* tmp;
            do
            {
                tmp=oldHead;
                //使用风险指针标记资源正在被引用，不允许其他线程删除
                hazardPtr.store(oldHead);
                oldHead=mHead.load();
            }while (tmp!=oldHead);
        }while (oldHead&&!mHead.compare_exchange_weak(oldHead, oldHead->mNext));

        hazardPtr.store(nullptr);
        std::shared_ptr<ValueType> result;
        if (oldHead)
        {
            //只要有可能，就回收已删除的节点数据
            result.swap(oldHead->mValue);

            //5 删除旧有的头节点之前，先核查它是否正被风险指针所指涉
            if(OutStandingHazardPointerFor(oldHead))    
            {
                //6 延迟删除
                ReclaimLater(oldHead);    
            }
            else
            {
                //7 删除头部节点
                delete oldHead;    
            }
            //8 删除没有风险的节点
            DeleteNodeWithNodeHazard();    
        }
        return result;
    }

private:
    static void DeleteNodes(Node* head)
    {
        while (head)
        {
            Node* next=head->mNext;
            delete head;
            head=next;
        }
    }

    void TryReclaim(Node* oldHead)
    {
        //1 原子变量判断仅有一个线程进入
        if (mNumOfThreadsInPop==1)
        {
            //2 当前线程把待删列表取出
            Node* nodeToDelete=mToBeDeleted.exchange(nullptr);
            //3 更新原子变量获取准确状态，判断pop是否仅仅正被当前线程唯一调用
            if (!--mNumOfThreadsInPop)
            {
                //4 如果唯一调用则将待删列表删除,在mNumOfThreadsInPop为0的一瞬间，我们判断可以清除待删列表，
                //即使下一刻立马有其他线程在Pop(此时他们使用的是新Head)
                DeleteNodes(nodeToDelete);
            }
            else if (nodeToDelete)
            {
                //5 如果pop还有其他线程调用且待删列表不为空，
                //则将待删列表首节点更新给to_be_deleted
                ChainPendingNodes(nodeToDelete);
            }
            delete oldHead;
        }
        else
        {
            //多个线程pop竞争head节点，此时不能删除old_head
            //将其放入待删列表
            ChainPendingNode(oldHead);
            --mNumOfThreadsInPop;
        }
    }
    
    void ChainPendingNode(Node* n)
    {
        ChainPendingNodes(n,n);
    }
    
    void ChainPendingNodes(Node* first,Node* last)
    {
        do
        {
            last->mNext = mToBeDeleted;
        }while (!mToBeDeleted.compare_exchange_weak(last->mNext, first));    
    }

    void ChainPendingNodes(Node* nodes)
    {
        Node* last=nodes;
        while (Node* next=last->mNext)
        {
            last=next;
        }
        ChainPendingNodes(nodes,last);
    }

private:
    void ReclaimLater(Node* node)
    {
        //注意这里使用new在堆上分配内存
        AddToReclaimList(new DataToReclaim(node));
    }

    void AddToReclaimList(DataToReclaim* reclaimNode)
    {
        do
        {
            reclaimNode->mNext=mNodeToBeDeleted;
        }while (!mNodeToBeDeleted.compare_exchange_weak(reclaimNode->mNext,reclaimNode));
    }

    //我们将要删除的节点做特殊处理，如果有线程使用它，就将他标记为正在使用，那么这个节点的指针就是风险指针
    //也就是不能被其他线程删除。
    void DeleteNodeWithNodeHazard()
    {
        DataToReclaim* current=mNodeToBeDeleted.load();
        while (current)
        {
            DataToReclaim* next=current->mNext;
            if (!OutStandingHazardPointerFor(current->mValue))
            {
                delete current;
            }
            else
            {
                AddToReclaimList(current);
            }
            current=next;
        }
    }
    
private:
    std::atomic<Node*> mHead;
    std::atomic<uint64_t> mNumOfThreadsInPop;
    std::atomic<Node*> mToBeDeleted;
    std::atomic<DataToReclaim*> mNodeToBeDeleted;
};

inline void TestLockFreeStack() {
    LockFreeStack<int> lockFreeStack;
    std::set<int>  rmv_set;
    std::mutex set_mtx;
    std::thread t1([&]() {
        for (int i = 0; i < 20000; i++) {
            lockFreeStack.Push(i);
            std::cout << "push data " << i << " success!" << std::endl;
            }
        });
    std::thread t2([&]() {
        for (int i = 0; i < 10000;) {
            auto head = lockFreeStack.Pop();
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
        for (int i = 0; i < 10000;) {
            auto head = lockFreeStack.Pop();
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
    
    assert(rmv_set.size() == 20000);
}