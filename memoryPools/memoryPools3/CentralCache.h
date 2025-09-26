#pragma once
#include<array>
#include<atomic>
#define FREE_LIST_SIZE 8
#define ALIGNMENT 8
#include "PageCache.h"
class CentralCache
{
public:
	//单例模式（每个类只有一个实例）
	static CentralCache& getInstance()
	{
		static CentralCache instance;
		return instance;
	}

	//void* fetchRange(size_t index);
	void* fetchRange(size_t index,size_t batchNum);
	void returnRange(void* strat, size_t size, size_t bytes);

private:
	//构造函数初始化
	CentralCache()
	{
		//初始化所有指针为nullptr的原子变量
		for (auto& ptr : centralFreeList_)//单例模式，多个线程共享一个对象，只初始化一次。因此初始化时，使用relaxed内存序是可以的。
		{
			ptr.store(nullptr, std::memory_order_relaxed);//使用内存序（仅保证单个原子变量的操作是原子的）
		}
		//初始化所有锁
		for (auto& lock : locks_)
		{
			lock.clear();//释放锁（解锁）
		}

		//test_and_set()将标志设置为true，并返回之前的值
		//clear()将标志设置为false
	}
	//从页缓存获取内存
	void* fetchFromPageCache(size_t size);

private:
	//中心缓存的自由链表
	std::array<std::atomic<void*>, FREE_LIST_SIZE> centralFreeList_;//atomic<void*>原子操作意味着对该指针的读取、写入和修改（如加载、存储、交换等）都是原子性的，不会出现数据竞争，因此可以在多线程环境中安全使用

	//用于同步的自旋锁（保护每个链表）
	std::array<std::atomic_flag, FREE_LIST_SIZE>locks_;//自旋锁数组（用于管理多个自旋锁），atomic_flag只有两个值true和false
};


//std::memory_order_acquire 
// 1. 确保当前线程中所有在释放操作（std::memory_order_release)之前的内存写入
// 2. 防止编译器和cpu将当前线程的后续读写操作重排到获取操作之前

//acquire和release通常成对使用
//线程A:[写操作]-->release操作 ->[其他操作]
//          |
//		    |同步关系
//		    |
//线程B:acquire操作-->[读操作] ->[其他操作]


//release操作：标记“发布”所有之前的写入
//acquire操作：标记“接收”所有已发布的写入

//应用场景
//1.自旋锁实现
//class SpinLock {
//	std::atomic_flag flag = ATOMIC_FLAG_INIT;
//public:
//	void lock() {
//		while (flag.test_and_set(std::memory_order_acquire))
//			; // 自旋等待
//	}
//
//	void unlock() {
//		flag.clear(std::memory_order_release);
//	}
//};

//2.双重检查锁定（线程安全单例）
//Singleton* Singleton::instance() {
//	Singleton* tmp = instance_.load(std::memory_order_acquire);
//	if (!tmp) {
//		std::lock_guard<std::mutex> lock(mutex_);
//		tmp = instance_.load(std::memory_order_relaxed);
//		if (!tmp) {
//			tmp = new Singleton;
//			instance_.store(tmp, std::memory_order_release);
//		}
//	}
//	return tmp;
//}

//3. 生产者-消费者队列
// 生产者
//data[index] = ...; // 生产数据
//ready.store(true, std::memory_order_release);
//
//// 消费者
//while (!ready.load(std::memory_order_acquire))
//; // 等待
//consume(data[index]); // 安全消费数据


//      内存顺序	               开销	            保证级别	                适用场景
//memory_order_seq_cst	           最高	      全局顺序一致（默认）	       需要强一致性的场景
//memory_order_acquire / release   中等	       同步点间的顺序性	          锁实现、共享数据同步
//memory_order_consume	            低	          依赖关系顺序	          数据依赖链（较少使用）
//memory_order_relaxed	           最低	          仅原子性保证	             计数器等简单场景


//acquire 通常需要与 release 或 seq_cst 配对才能发挥完整作用