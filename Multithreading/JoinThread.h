#pragma once
#include <thread>
#include <vector>

class JoinThreads
{
public:
    explicit JoinThreads(std::vector<std::thread>& ts):threads(ts){}

    ~JoinThreads()
    {
        for (auto& t : threads)
        {
            if (t.joinable()) t.join();
        }
    }
private:
    std::vector<std::thread>& threads;
};
