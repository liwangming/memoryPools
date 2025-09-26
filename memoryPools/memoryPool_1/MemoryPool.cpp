#include"MemoryPool.h"
#include <cassert>
//具体的函数实现
namespace memoryPool
{
	//构造函数
	MemoryPool::MemoryPool(size_t BlockSize) : BlockSize_(BlockSize) {}

	//析构函数
	MemoryPool::~MemoryPool()
	{
		//把连续的block删除
		Slot* cur = firstBlock_;   //定义一个指针指向firstBlock_(将firstBlock指向的地址值赋给cur指针（cur指向该地址）)
		while (cur)//遍历内存池，释放空间
		{
			Slot* next = cur->next;//定义一个指针指向cur的下一个地址。
			//等同于free(reinterpret_cast<void*>(firstBlock_));
			//转化为void 指针，因为void类型不需要调用析构函数，只释放空间。
			operator delete(reinterpret_cast<void*>(cur));//将cur指向的空间释放
			cur = next;//将cur指针指向next指针指向的地址。
		}
	}


	void MemoryPool::init(size_t size)//内存池类参数初始化
	{
		assert(size > 0); //assert的核心作用就像代码的安检员，专门在开发阶段抓问题。当size不大于0时，程序会主动报错退出，避免后续产生更严重的错误比如内存越界。这其实体现了防御性编程的思想——提前拦截非法状态。
		SlotSize_ = size;
		firstBlock_ = nullptr;
		curSlot_ = nullptr;
		freeList_ = nullptr;
		lastSlot_ = nullptr;
	}

	void* MemoryPool::allocate()  //内存分配
	{
		//优先使用空闲链表中的内存槽
		if (freeList_ != nullptr)//空闲链表不为空
		{
			std::lock_guard < std::mutex>lock(mutexForFreeList_); //使用互斥锁，保证线程安全。
			if (freeList_ != nullptr)//空闲链表不为空
			{
				Slot* temp = freeList_;//定义指针temp置为表头（空闲链表中freeList_所存储的）地址
				freeList_ = freeList_->next; //freeList_的头结点后移一个。
				return temp;//返回之前的头节点（第一个空闲内存槽地址）
			}	
		}

		Slot* temp;
		
		std::lock_guard<std::mutex> lock(mutexForBlock_);//使用互斥锁，保证线程安全。有效防止数据竞争（data race）和死锁（deadlock）
		if (curSlot_ >= lastSlot_)
		{
			//当前内存块已无内存槽可用，开辟一块新的内存
			allocateNewBlock();
		}

		temp = curSlot_;
		curSlot_ += SlotSize_ / sizeof(Slot);
		
		return temp;
	}

	void MemoryPool::deallocate(void* ptr)
	{
		if (ptr) 
		{
			//回收内存，将内存通过头插法插入到空闲链表中
			std::lock_guard<std::mutex>lock(mutexForFreeList_);
			reinterpret_cast<Slot*>(ptr)->next = freeList_;// reinterpret_cast 是C++中的一种类型转换运算符，它允许将任意指针类型转换为另一个指针类型，甚至可以将整数类型转换为指针类型（反之亦然）
			freeList_ = reinterpret_cast<Slot*>(ptr);
		}
	}

	void MemoryPool::allocateNewBlock()
	{
		//头插法插入新的内存块
		void* newBlock = operator new(BlockSize_);
		reinterpret_cast<Slot*>(newBlock)->next = firstBlock_;
		firstBlock_ = reinterpret_cast<Slot*>(newBlock);

		char* body = reinterpret_cast<char*>(newBlock) + sizeof(Slot*);
		size_t paddingSize = padPointer(body, SlotSize_);//计算对齐需要填充内存的大小
		curSlot_ = reinterpret_cast<Slot*>(body + paddingSize);

		//超过该标记位置，则说明内存块已无内存槽可用，需要向系统申请新的内存块，更新lastSlot和freeList
		lastSlot_ = reinterpret_cast<Slot*>(reinterpret_cast<size_t>(newBlock) + BlockSize_ - SlotSize_ + 1);
		freeList_ = nullptr;
	}


	//指针对齐到槽大小的倍数位置
	size_t MemoryPool::padPointer(char* p, size_t align)
	{
		//align是槽大小
		return (align - reinterpret_cast<size_t>(p)) % align;

	}

	void HashBucket::initMemoryPool()
	{
		for (int i = 0; i < MEMORY_POOL_NUM; i++)
		{
			getMemoryPool(i).init((i + 1) * SLOT_BASE_SIZE);
		}
	}

	//单例模式
	MemoryPool& HashBucket::getMemoryPool(int index)
	{
		static MemoryPool memoryPool[MEMORY_POOL_NUM];
		return memoryPool[index];
	}
}//namespace memoryPool
