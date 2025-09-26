#include"PageCache.h"

//中心缓存（CentralCache中需要调用）
//页缓存中的开辟内存操作
void* PageCache::allocateSpan(size_t numPages)
{
	std::lock_guard<std::mutex> lock(mutex_);//阻塞等待锁，以下代码为受保护的临界区，当一个线程持有锁时其他线程将处于阻塞状态（被挂起进入休眠状态），等待开锁（互斥锁）函数结束后锁被释放

	//查找合适的空闲空间span
	//lower_bound函数返回第一个大于等于numPages的元素的迭代器

	//1.先从空闲列表中查找
	auto it = freeSpans_.lower_bound(numPages);
		if (it != freeSpans_.end())
		{
			Span* span = it->second;

			//将取出的span从原有的空闲链表freeSpan_[it->first]中移除
			if (span->next)//如果span->next不为空
			{
				freeSpans_[it->first] = span->next;//纵向链表操作
			}
			else
			{
				freeSpans_.erase(it);//若为空则释放it指向的地址。将指针置为空
			}

			//2.如果找到的span过大，进行分割
			if (span->numPages > numPages)
			{
				//分割出需要的页数，剩余超出的部分放回空闲列表
				Span* newSpan = new Span;
				
				//剩余页的首地址（分割剩下的未使用部分用newSpan接收。使用的部分是被分割后的span）
				newSpan->pageAddr = static_cast<char*>(span->pageAddr) + numPages * PAGE_SIZE;//将span指向的内存（页）的首地址转为char*类型再与实际需要的存储空间长度进行加和。
				//void* --> char*
				//numpages是需要的页数，PAGE_SIZE=4096是4K大小的单元页。

				newSpan->numPages = span->numPages - numPages;//剩余页数
				newSpan->next = nullptr;//将分割剩余出来的部分的next指针置为空

				//将超出部分（剩余部分newSpan）放回到空闲Span*列表头部
				auto& list = freeSpans_[newSpan->numPages];//找到剩余部分对应的页数的链表头部指针，使用list引用接收（起别名）
				newSpan->next = list;//将newSpan的next指针指向当前对应页数的链表头部指针指向的地址
				list = newSpan;//将头部指针指向（置为）newSpan指向的地址。

				span->numPages = numPages;//更新span的页数值
			}

			//记录span信息用于回收
			spanMap_[span->pageAddr] = span;  //std::map<void*, Span*> spanMap_;管理已分配内存，用于内存回收（页号到sapn的映射）   //pageAddr是void*类型，spanMap_[span->pageAddr]对应的是Span*类型。
			return span->pageAddr;   //返回使用的页起始位置（void*类型）
		}

		//3.没有合适的空闲内存(空闲链表中没有合适的空闲内存)，向系统申请
		void* memory = systemAlloc(numPages);//从系统分配出numPages页的内存（返回裸内存的起始地址（首地址）），使用void* 的变量memory接收首地址
		if (!memory)//若memory为空，则返回空指针，表示向系统申请失败（感觉此时应该抛出异常，或者在调用该函数的部分抛出也可以）
		{
			return nullptr;
		}

		//memory不为空，系统申请成功。新建Span* 类型的变量接收系统分配的内存
		Span* span = new Span;
		span->pageAddr = memory;//接收首地址
		span->numPages = numPages;//接收页数
		span->next = nullptr;    //将指向下一个页的指针置为空（因为每次向系统申请了一个内存块。多线程情况下有锁保证操作的顺序和原子性）
}


//内存回收（函数），将回收的内存放入freeSpans_中
void PageCache::deallocateSpan(void* ptr, size_t numPages)//ptr回收内存的首地址，numPages回收内存的页数
{
	std::lock_guard<std::mutex>lock(mutex_);//互斥锁

	//1.查找要释放的span，没找到代表不是PageCache分配的内存，直接返回
	auto it = spanMap_.find(ptr);
	if (it == spanMap_.end())
	{
		return;
	}
	Span* span = it->second;//找到span后，用变量接收。

	//2.要回收的（ptr指向）尝试与相邻且空闲的span合并
	void* nextAddr = static_cast<char*>(ptr) + numPages * PAGE_SIZE;//nextAddr接收与ptr相邻的下一块儿内存的首地址
	auto nextIt = spanMap_.find(nextAddr);//如果在spanMap_中能找到相邻的下一块内存的首地址（在页缓存已开辟的内存区域内）返回是map<void*,Span*>类型的迭代器,在堆上开辟了空间。
	/*if (nextIt != spanMap_.end())//可找到
	{	
		Span* nextSpan = nextIt->second;//接收相邻内存块儿对应的Span*；

		auto& nextList = freeSpans_[nextSpan->numPages];//在freeSpans_列表中找到numPages对应的链表的头节点。
		if (nextList == nextSpan)//如果nextSpan是链表的头节点
		{
			nextList = nextSpan->next;//将nextSpan从链表中移除，链表头结点换为nextSpan指向的下一个节点
		}
		else//如果nextSpan不是链表头结点
		{
			Span* prev = nextList;//使用变量prev接收nextList   头结点指针（头结点内存首地址）
			while (prev->next != nextSpan)//遍历整个链表直到prev->next==nextSpan，即prev是nextSpan的上一个节点
			{
				if (prev->next == nullptr)
				{
					break;
				}
				prev = prev->next;
				
			}
			if (prev->next != nullptr)
			{
				prev->next = nextSpan->next;//当前节点的下一个节点置为nextSpan的下一个节点，即移除nextSpan所在节点
			}	
		}

		//合并span
		span->numPages += nextSpan->numPages;//更新页数
		spanMap_.erase(nextAddr);//从spanMap_中移除nextAddr(内存首地址)对应的Span*
		delete nextSpan;//将表示相邻Span*的指针删除（删除nextSpan指向的堆上Span对象，释放其内存，nextIt创建时开辟的）
		//nextSpan=nullptr;
	}*/

	if (nextIt != spanMap_.end())//可找到
	{
		Span* nextSpan = nextIt->second;//接收相邻内存块儿对应的Span*；
		bool flag = true;

		auto& nextList = freeSpans_[nextSpan->numPages];//在freeSpans_列表中找到numPages对应的链表的头节点。
		if (nextList == nextSpan)//如果nextSpan是链表的头节点
		{
			nextList = nextSpan->next;//将nextSpan从链表中移除，链表头结点换为nextSpan指向的下一个节点
		}
		else//如果nextSpan不是链表头结点
		{
			Span* prev = nextList;//使用变量prev接收nextList   头结点指针（头结点内存首地址）
			while (prev->next != nextSpan)//遍历整个链表直到prev->next==nextSpan，即prev是nextSpan的上一个节点
			{
				if (prev->next == nullptr)
				{
					flag = false;
					break;
				}
				prev = prev->next;

			}
			if (prev->next != nullptr)
			{
				prev->next = nextSpan->next;//当前节点的下一个节点置为nextSpan的下一个节点，即移除nextSpan所在节点
			}
		}

		if (flag)//加入标记，当相邻内存已被释放时才合并。
		{
			//合并span
			span->numPages += nextSpan->numPages;//更新页数
			spanMap_.erase(nextAddr);//从spanMap_中移除nextAddr(内存首地址)对应的Span*
			delete nextSpan;//将表示相邻Span*的指针删除（删除nextSpan指向的堆上Span对象，释放其内存，nextIt创建时开辟的）
			//nextSpan=nullptr;
		}	
	}

	//3.未找到或合并后的span放入空闲列表
	auto& list = freeSpans_[span->numPages];
	span->next = list;//span的next指针指向list
	list = span;//list更新为头结点
}



