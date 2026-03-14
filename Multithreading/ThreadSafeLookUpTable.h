#pragma once
#include <mutex>
#include "list"
#include "shared_mutex"
#include "vector"
#include "map"
#include <functional>
#include <iostream>
#include <set>

template<typename KeyType, typename ValueType>
class ThreadSafeLookupTable;

//存储哈希值相同的元素
template<typename KeyType, typename ValueType>
class Bucket
{
	friend class ThreadSafeLookupTable<KeyType,ValueType>;
public:
	using BucketValue = std::pair<KeyType, ValueType>;
	using BucketData = std::list<BucketValue>;
	using BucketIterator = typename BucketData::iterator;

private:
	BucketIterator Find(const KeyType& key)
	{
		return std::find_if(mData.begin(), mData.end(), [&key](const BucketValue& value)
			{
				return value.first == key;
			});
	}

	ValueType GetValue(const KeyType& key,bool& isFind)
	{
		std::shared_lock<std::shared_mutex> lock(mMutex);
		auto it = Find(key);
		if (it != mData.end())
		{
			isFind = true;
			return it->second;
		}
		else
		{
			isFind=false;
			throw std::runtime_error("Key not found");
		}
	}

	void InsertKey(const KeyType& key, const ValueType& value)
	{
		std::unique_lock<std::shared_mutex> lock(mMutex);
		auto it = Find(key);
		if (it == mData.end())
		{
			mData.emplace_back(key,value);
		}
		else
		{
			it->second = value;
		}
	}

	void RemoveKey(const KeyType& key)
	{
		std::unique_lock<std::shared_mutex> lock(mMutex);
		auto it = Find(key);
		if (it != mData.end())
		{
			mData.erase(it);
		}
		else
		{
			throw std::runtime_error("Key not found");
		}
	}

private:
	BucketData mData;
	std::shared_mutex mMutex;
};

template<typename KeyType, typename ValueType>
class ThreadSafeLookupTable
{
public:
	using BucketType = Bucket<KeyType, ValueType>;
	
	explicit ThreadSafeLookupTable(size_t size=20,const std::hash<KeyType>& haser=std::hash<KeyType>{}):mBuckets(size),hasher(haser)
	{
		mBuckets.resize(size);
		for (size_t i = 0; i < size; i++)
		{
			mBuckets[i].reset(new BucketType());
		}
	}
	
	BucketType& GetBucket(const KeyType& key)
	{
		std::size_t index = hasher(key) % mBuckets.size();
		return *mBuckets[index];
	}

	ValueType GetValue(const KeyType& key,bool& isFind)
	{
		return GetBucket(key).GetValue(key,isFind);
	}

	void InsertKey(const KeyType& key, const ValueType& value)
	{
		GetBucket(key).InsertKey(key, value);
	}

	void RemoveKey(const KeyType& key)
	{
		GetBucket(key).RemoveKey(key);
	}

	std::map<KeyType,ValueType> GetMapCopy()
	{
		const size_t BuekctesSize=mBuckets.size();
		std::map<KeyType,ValueType> result;

		std::vector<std::unique_lock<std::shared_mutex>> locks;
		locks.reserve(BuekctesSize);
		for (int i = 0; i < BuekctesSize; i++)
		{
			locks.emplace_back(std::unique_lock<std::shared_mutex>(mBuckets[i]->mMutex));  // 这样 lock 才不会被立即销毁
		}

		for (int i=0;i<BuekctesSize;i++)
		{
			typename BucketType::BucketIterator it= mBuckets[i]->mData.begin();
			while (it!=mBuckets[i]->mData.end())
			{
				result.emplace(*it);
				++it;
			}
		}

		return result;
	}

private:
	std::vector<std::unique_ptr<BucketType>> mBuckets;
	std::hash<KeyType> hasher{};
};

inline void TestThreadSafeLookUpTable()	
{
	ThreadSafeLookupTable<int,int> table;
	std::set<int> remove_vector;
	
	std::thread t1([&]()
	{
		for (int i = 0; i < 100; i++)
		{
			table.InsertKey(i,i);
		}
	});

	std::thread t2([&]()
	{
		bool isFind=false;
		for (int i = 0; i < 100;)
		{
			try
			{
				auto find_result=table.GetValue(i,isFind);
				if (isFind)
				{
					table.RemoveKey(i);
					remove_vector.insert(i);
					i++;
				}
			}
			catch (const std::runtime_error& e)
			{
				std::cout << e.what()<<std::endl;
			}

		}
	});

	std::thread t3([&]()
	{
		for (int i = 100; i < 200; i++)
		{
			table.InsertKey(i,i);
		}
	});

	t1.join();
	t2.join();
	t3.join();
	
	std::map<int,int> copy_map=table.GetMapCopy();

	for (auto& i:remove_vector)
	{
		std::cout<<"Removed Data : "<< i<<std::endl;
	}

	for (const auto [fst, snd]:copy_map)
	{
		std::cout<<"Key : "<<fst<<"   "<<"Value : "<<snd<<std::endl;
	}
}
