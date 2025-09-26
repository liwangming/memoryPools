#pragma once
#include <mutex>
#include<cassert>
#include<atomic>
#include<memory>
#include<cstdint>

namespace memoryPool
{
#define MEMORY_POOL_NUM 64  //哈希桶索引数量0-->63
#define SLOT_BASE_SIZE 8    //SlotSize=8(最小槽大小)
#define MAX_SLOT_SIZE 512   //SoltSize=512(最大槽大小)


	struct Slot //结构体    用于构建链表
	{
		//Slot* next;//指向下一个Slot的指针
		std::atomic<Slot*> next;
	};

	class MemoryPool  //内存池类
	{
	public:
		MemoryPool(size_t BlockSize = 4096);//构造函数
		~MemoryPool();//析构函数

		void init(size_t);//初始化函数

		void* allocate();//内存分配函数
		void deallocate(void*);

	private:
		void allocateNewBlock();
		size_t padPointer(char* p, size_t align);

		//使用CAS操作进行无锁入队和出队
		bool pushFreeList(Slot* slot);
		Slot* popFreeList();


	private:
		int BlockSize_;//内存块大小
		int SlotSize_;//槽大小
		Slot* firstBlock_;//指向内存池管理的首个实际内存
		Slot* curSlot_;//指向当前未被使用过的槽
		//Slot* freeList_;//指向空闲的槽（被使用后又被释放的槽）
		std::atomic<Slot*> freeList_;//修改为原子指针
		Slot* lastSlot_;//作为当前内存块中最后能够存放元素的位置标识（超过该位置需要申请新的内存块）
		//std::mutex mutexForFreeList_;//保证freeList_在多线程操作中的原子性
		// 
		//保留块分配的互斥锁
		std::mutex mutexForBlock_;//保证多线程情况下避免不必要的重复开辟内存导致的浪费行为
	};

	class HashBucket
	{
	public:
		static void initMemoryPool();//初始化内存池系统（索引0到63，共64个内存池）
		static MemoryPool& getMemoryPool(int index);//根据索引获取对应的内存池对象

		static void* useMemory(size_t size) //根据请求的内存大小分配内存
		{
			if (size <= 0) {
				return nullptr;
			}
			if (size > MAX_SLOT_SIZE)//大于512字节，直接使用new开辟空间
			{
				return operator new(size);
			}
			//使用内存池
			return getMemoryPool(((size + 7) / SLOT_BASE_SIZE) - 1).allocate();
		}

		static void freeMemory(void* ptr, size_t size) //释放内存ptr代表之前已分配的内存对应 void* useMemory(size_t size)
		{
			if (!ptr)
			{
				return;
			}
			if (size > MAX_SLOT_SIZE)
			{
				operator delete(ptr);
				return;
			}
			getMemoryPool(((size + 7) / SLOT_BASE_SIZE) - 1).deallocate(ptr);
		}
		template<typename T, typename...Args>
		friend T* newElement(Args&&...args);

		template<typename T>
		friend void  deleteElement(T* p);
	};

	template<typename T, typename...Args>
	T* newElement(Args&&...args) {
		T* p = nullptr;
		//根据元素大小选取合适的内存池分配内存
		if ((p = reinterpret_cast<T*>(HashBucket::useMemory(sizeof(T)))) != nullptr) {
			new(p) T(std::forward<Args>(args)...);
		}
		return p;
	}

	template<typename T>
	void deleteElement(T* p)
	{
		//对象析构
		if (p)
		{
			p->~T();
			//内存回收
			HashBucket::freeMemory(reinterpret_cast<void*>(p), sizeof(T));
		}
	}
}