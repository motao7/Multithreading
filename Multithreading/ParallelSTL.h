#pragma once
#include <future>
#include <numeric>
#include <thread>
#include <vector>
#include "JoinThread.h"

template<typename Iterator,typename Func>
void ParallelForEach(Iterator first,Iterator last,Func f)
{
    const unsigned long length = std::distance(first,last);
    if (length == 0) return;

    constexpr unsigned long minPerThread=25;
    const unsigned long maxThreadsNum=(length+minPerThread-1)/minPerThread;
    const unsigned long  hardwareThreads=std::thread::hardware_concurrency();
    const unsigned long threadsNum=std::min(hardwareThreads!=0?hardwareThreads:2,maxThreadsNum);
    const unsigned long blockSize=length/threadsNum;

    //threadsNum-1
    std::vector<std::future<void>> futures(threadsNum-1);
    std::vector<std::thread> threads(threadsNum-1);
    JoinThreads joiner(threads);
    Iterator blockStart=first;
    for (unsigned long i=0;i<(threadsNum-1);++i)
    {
        Iterator blockEnd=blockStart;
        std::advance(blockEnd,blockSize);
        std::packaged_task<void(void)> task([=]()
        {
            std::for_each(blockStart,blockEnd,f);
        });
        futures[i] = task.get_future();
        threads[i] = std::thread(std::move(task));
        blockStart=blockEnd;
    }
    //剩下的主线程处理，ThreadNum已经处理好数量关系了不用担心越界
    std::for_each(blockStart,last,f);
    for (unsigned long i=0;i<(threadsNum-1);++i)
    {
        futures[i].get();
    }
}

template<typename Iterator,typename Func>
void AsyncForEach(Iterator first,Iterator last,Func f)
{
    const unsigned long length = std::distance(first,last);
    if (length == 0) return;
    constexpr unsigned long minPerThread=25;
    if (length<(2*minPerThread))
    {
        std::for_each(first,last,f);
    }
    else
    {
        const Iterator midPoint=first+length/2;
        std::future<void> firstHalf=std::async(&AsyncForEach<Iterator,Func>,first,midPoint,f);
        AsyncForEach(midPoint,last,f);
        firstHalf.get();
    }
}

template<typename Iterator,typename MatchType>
Iterator ParallelFind(Iterator first,Iterator last,MatchType match)
{
    struct FindElement
    {
        void operator()(Iterator begin,Iterator end,MatchType match,std::promise<Iterator>* result,std::atomic<bool>* doneFlag)
        {
            try
            {
                for (;(begin!=end)&&!doneFlag->load();++begin)
                {
                    if (*begin == match)
                    {
                        result->set_value(begin);
                        doneFlag->store(true);
                        return;
                    }
                }
            }
            catch (...)
            {
                try
                {
                    result->set_exception(std::current_exception());
                    doneFlag->store(true);
                }
                catch (...)
                {
                }
            }
        }
    };

    const unsigned long length = std::distance(first,last);
    if (!length) return last;
    const unsigned long minPerThread=25;
    const unsigned long maxThreadsNum=(length+minPerThread-1)/minPerThread;
    const unsigned long hardwareThreads=std::thread::hardware_concurrency();
    const unsigned long threadNum=std::min(hardwareThreads!=0?hardwareThreads:2,maxThreadsNum);
    const unsigned long blockSize=length/threadNum;

    std::promise<Iterator> result;
    std::atomic<bool> doneFlag(false);
    std::vector<std::thread> threads(threadNum-1);
    {
        JoinThreads joiner(threads);
        Iterator blockStart=first;
        for (unsigned long i=0;i<threadNum-1;++i)
        {
            Iterator blockEnd=blockStart;
            std::advance(blockEnd,blockSize);
            threads[i] = std::thread(FindElement(),blockStart,blockEnd,match,&result,&doneFlag);
            blockStart=blockEnd;
        }
        FindElement()(blockStart,last,match,&result,&doneFlag);

        if (!doneFlag.load()) return last;

        return result.get_future().get();
    }
}

//通过promise实现线程之间的串行，当promise的fugure.get时线程之间开始并行
template<typename Iterator>
void ParallelPartialSum(Iterator first,Iterator last)
{
    using valueType=typename std::iterator_traits<Iterator>::value_type;
    struct ProcessChunk
    {
        void operator()(Iterator begin,Iterator end,std::future<valueType>* previousEndValue,std::promise<valueType>* endValue)
        {
            try
            {
                std::partial_sum(begin,end,begin);
                if (previousEndValue)
                {
                    valueType addend=previousEndValue->get();
                    //优先设置endValue，让串行变为并行
                    if (endValue)
                    {
                        *end+=addend;
                        endValue->set_value(*end);
                    }

                    std::for_each(begin,(end-1),[addend](valueType& item)
                    {
                        item+=addend;
                    });
                }
                else if (endValue)
                {
                    endValue->set_value(*last);
                }
            }
            catch (...)
            {
                if (endValue)
                {
                    endValue->set_exception(std::current_exception());
                }
                else
                {
                    throw;
                }
            }
        }
    };

    const unsigned long length = std::distance(first,last);
    if (!length) return;
    const unsigned long minPerThread=25;
    const unsigned long maxThreadsNum=(length+minPerThread-1)/minPerThread;
    const unsigned long hardwareThreads=std::thread::hardware_concurrency();
    const unsigned long threadNum=std::min(hardwareThreads!=0?hardwareThreads:2,maxThreadsNum);
    const unsigned long blockSize=length/threadNum;
    std::vector<std::thread> threads(threadNum-1);
    //分配空间，并未每一个位置添加valueType类型的对象(采取默认构造)
    std::vector<std::promise<valueType> > endValues(threadNum-1);
    //只分配空间,pushBack直接插入到index[0]而不是[threadNum-1]
    std::vector<std::future<valueType> > previousEndValues;
    previousEndValues.reserve(threadNum-1);
    JoinThreads joiner(threads);
    Iterator blockStart=first;
    for (unsigned long i=0;i<threadNum-1;++i)
    {
        Iterator blockEnd=blockStart;
        std::advance(blockEnd,blockSize);
        threads[i]=std::thread(ProcessChunk(),blockStart,blockEnd,(i!=0)?&previousEndValues[i-1]:0,&endValues[i]);
        blockStart=blockEnd;
        ++blockStart;
        previousEndValues.push_back(endValues[i].get_future());
    }
    Iterator finalElement=blockStart;
    std::advance(finalElement,std::distance(blockStart,last)-1);
    ProcessChunk()(blockStart,finalElement,(threadNum>1)?&previousEndValues.back():0,0);
}