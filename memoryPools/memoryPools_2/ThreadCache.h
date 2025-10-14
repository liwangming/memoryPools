#pragma once
//线程本地缓存
#include<array>
#define FREE_LIST_SIZE 8
#define ALIGNMENT 8
#define MAX_BYTES 512
#include"CentralCache.h"

namespace memoryPool
{
class ThreadCache
{
public:
	//单例模式，每个线程一个实例
	static ThreadCache* getInstance()
	{
		static thread_local ThreadCache instance;//thread_local 是 C++11 引入的线程局部存储关键字，用于声明每个线程拥有独立副本的变量。与全局变量不同，thread_local 变量的生命周期绑定到线程而非整个程序，每个线程访问的都是自己独有的实例。
		return &instance;
	}

	void* allocate(size_t size);
	void deallocate(void* ptr, size_t size);
private:
	ThreadCache()
	{
		//初始化自由链表和大小统计
		freeList_.fill(nullptr);
		freeListSize_.fill(0);
	}
	//从中心缓存获取内存
	void* fetchFromCentralCache(size_t index);
	//归还内存到中心缓存
	void returnToCentralCache(void* start, size_t size);

	bool shouldReturnToCentralCache(size_t index);

	//每个线程的自由链表数组
	std::array<void*, FREE_LIST_SIZE> freeList_;
	std::array<size_t, FREE_LIST_SIZE> freeListSize_;//自由链表大小统计


};
}







