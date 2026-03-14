#pragma once
#include <memory>

template<typename ValueType>
class SingleRefStack
{
public:
    SingleRefStack():mHead(nullptr){}
    
    ~SingleRefStack(){}

    void Push(const ValueType& value)
    {
        RefNode* newNode = new RefNode(value);
        do
        {
            newNode->mNodePtr->mNext = mHead.load();
        }
        while (!mHead.compare_exchange_weak(newNode->mNodePtr->mNext, newNode));
    }

    std::shared_ptr<ValueType> Pop()
    {
        //改用引用而不是指针，防止多线程访问同一块地址区域
        RefNode oldHead = mHead.load();
        while (true)
        {
            //1 只要执行pop就对引用计数+1并更新到head中
            RefNode newHead;

            //精髓在于这里的newHead采用的是oldHead的副本，防止了oldHead被删除还对oldHead原先那块内存操作的问题
            do
            {
                newHead=oldHead;
                newHead.mRefCount+=1;
            }
            while (!mHead.compare_exchange_weak(oldHead, newHead));
            oldHead=newHead;

            auto* nodePtr=oldHead.mNodePtr;
            if (nodePtr== nullptr) return nullptr;
            
            //比较head和oldHead是否相等则更新Head，否则说明Head已经被其他线程修改
            if (mHead.compare_exchange_strong(oldHead, oldHead->mNext))
            {
                std::shared_ptr<ValueType> result;
                result.swap(nodePtr->mData);

                int increaseCount=oldHead.mRefCount-2;
                if (nodePtr->mDecCount.fetch_add(increaseCount)==-increaseCount) delete nodePtr;

                return result;
            }
            else
            {
                if (nodePtr->mDecCount.fetch_sub(1)==1) delete nodePtr;
            }
        }
    }
    
private:
    struct RefNode;

    struct Node
    {
        std::shared_ptr<ValueType> mData;
        RefNode* mNext;
        Node(const ValueType& value): mData(std::make_shared<ValueType>(value)), mNext(nullptr){}

        std::atomic<int> mDecCount;
    };
    
    struct RefNode
    {
        int mRefCount;
        Node* mNodePtr;

        RefNode(const ValueType& value):mNodePtr(new Node(value)),mRefCount(1){}
        RefNode():mNodePtr(nullptr),mRefCount(0){}
    };

    //精髓在于这里采用引用而不是指针
    std::atomic<RefNode> mHead;
};
