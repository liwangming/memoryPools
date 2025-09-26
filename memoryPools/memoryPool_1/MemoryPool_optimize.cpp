#include"MemoryPool_optimize.h"
#include <cassert>
//具体的函数实现
namespace memoryPool
{
	//构造函数
	MemoryPool::MemoryPool(size_t BlockSize) : BlockSize_(BlockSize) ,SlotSize_(0),firstBlock_(nullptr),
		curSlot_(nullptr),freeList_(nullptr),lastSlot_(nullptr)
	{}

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
		assert(size > 0);
		SlotSize_ = size;
		firstBlock_ = nullptr;
		curSlot_ = nullptr;
		//freeList_ = nullptr;
		freeList_.store(nullptr, std::memory_order_relaxed);
		lastSlot_ = nullptr;
	}

	//实现无锁入队操作 (将使用过释放的内存槽放到空闲链表中)
	bool MemoryPool::pushFreeList(Slot* slot)
	{
		while (true)
		{
			//获取当前头节点
			Slot* oldHead = freeList_.load(std::memory_order_relaxed);
			//将新节点的next指向头节点
			slot->next.store(oldHead, std::memory_order_relaxed);


			
			//尝试将新节点设置为头节点
			//如果相等，则将freeList_设置为slot（新值），并返回true。
			//如果不相等，说明在操作过程中有其他线程修改了链表头节点（比如插入了其他节点）。
			//此时，compare_exchange_weak会自动将oldHead更新为当前链表的最新头节点（即freeList_的当前值），并返回false。
			if (freeList_.compare_exchange_weak(
				oldHead, //当前头节点（预期值）
				slot,    //待插入节点（新值）
				std::memory_order_release,//成功时的内存序  //返回true
				std::memory_order_relaxed)) //失败时的内存序  //返回false,重试
			{
				return true;
			}
			//CAS失败则重试
		}
	}

	//实现无锁出队操作（使用空闲链表中的内存，从空闲链表的头部开始取内存槽，并更新空闲链表）
	Slot* MemoryPool::popFreeList()
	{
		while (true)
		{
			Slot* oldHead = freeList_.load(std::memory_order_relaxed);
			if (oldHead == nullptr) 
			{
				return nullptr;//队列为空
			}

			//获取下一个节点
			Slot* newHead = oldHead->next.load(std::memory_order_relaxed);

			//尝试更新头节点
			if (freeList_.compare_exchange_weak(
				oldHead,
				newHead,
				std::memory_order_acquire,//成功时保证后续操作看到之前修改
				std::memory_order_relaxed))//失败时无需严格同步，只需重试
			{
				return oldHead;
			}
			//CAS失败则重试
		}
	}

	void* MemoryPool::allocate() {
		
		Slot* slot = popFreeList();//优先使用空闲链表中内存槽
		if (slot != nullptr) {
			return slot;
		}


		//如果空闲链表为空，则分配新的内存(空闲链表上的槽均被使用。或初次使用时)
		std::lock_guard<std::mutex> lock(mutexForBlock_);//使用锁，保证在多线程下避免重复开辟内存，造成开销
		if (curSlot_ >= lastSlot_) //判断当前节点是否超过block的最后一个节点，若超过，则开辟一块新的内存池。
		{
			allocateNewBlock();
		}

		//使用内存池中未被使用过的内存槽。
		Slot* result = curSlot_;//将当前指针保存在result中
		curSlot_ = reinterpret_cast<Slot*>(
			reinterpret_cast<char*>(curSlot_) + SlotSize_
			);//当前槽地址转换为char类型，加上槽长度。整体再转换为Slot*类型。表示当前槽更新到下一个地址（推进SlotSize_个字节）
		return result;
	}


	//void* MemoryPool::allocate()  //内存分配
	//{
	//	//优先使用空闲链表中的内存槽
	//	if (freeList_ != nullptr)//空闲链表不为空
	//	{
	//		{
	//			std::lock_guard < std::mutex>lock(mutexForFreeList_); //使用互斥锁，保证线程安全。
	//			if (freeList_ != nullptr)//当前结点不为空
	//			{
	//				Slot* temp = freeList_;//定义指针temp指向当前节点（空闲链表中freeList_）地址
	//				freeList_ = freeList_->next; //freeList_指向下一个结点地址
	//				return temp;
	//			}
	//		}
	//	}

	//	Slot* temp;
	//	{
	//		std::lock_guard<std::mutex> lock(mutexForBlock_);//使用互斥锁，保证线程安全。有效防止数据竞争（data race）和死锁（deadlock）
	//		if (curSlot_ >= lastSlot_)
	//		{
	//			//当前内存块已无内存槽可用，开辟一块新的内存
	//			allocateNewBlock();
	//		}

	//		temp = curSlot_;
	//		curSlot_ += SlotSize_ / sizeof(Slot);
	//	}
	//	return temp;
	//}


	void MemoryPool::deallocate(void* ptr)
	{
		if (!ptr)return;

		Slot* slot = static_cast<Slot*>(ptr);
		pushFreeList(slot);//释放内存槽，并将其放到空闲链表上。
	}

	//void MemoryPool::deallocate(void* ptr)
	//{
	//	if (ptr)
	//	{
	//		//回收内存，将内存通过头插法插入到空闲链表中
	//		std::lock_guard<std::mutex>lock(mutexForFreeList_);
	//		reinterpret_cast<Slot*>(ptr)->next = freeList_;// reinterpret_cast 是C++中的一种类型转换运算符，它允许将任意指针类型转换为另一个指针类型，甚至可以将整数类型转换为指针类型（反之亦然）
	//		freeList_ = reinterpret_cast<Slot*>(ptr);
	//	}
	//}

	void MemoryPool::allocateNewBlock()
	{
		//头插法插入新的内存块
		void* newBlock = operator new(BlockSize_);
		reinterpret_cast<Slot*>(newBlock)->next = firstBlock_;
		firstBlock_ = reinterpret_cast<Slot*>(newBlock);

		char* body = reinterpret_cast<char*>(newBlock) + sizeof(Slot*);
		size_t paddingSize = padPointer(body, SlotSize_);//计算对齐需要填充内存的大小
		curSlot_ = reinterpret_cast<Slot*>(body + paddingSize);

		//超过该标记位置，则说明内存块已无内存槽可用，需要向系统申请新的内存块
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
