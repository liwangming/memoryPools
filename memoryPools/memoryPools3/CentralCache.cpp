#include"CentralCache.h"
#include<thread>
//每次从PageCach获取span大小(以页为单位)
static const size_t SPAN_PAGES = 8;
void* CentralCache::fetchRange(size_t index,size_t batchNum)
{
	//索引检查，当索引大于等于FREE_LIST_SIZE时，说明申请内存过大，应直接向系统申请
	if (index >= FREE_LIST_SIZE||batchNum==0)
	{
		return nullptr;
	}

	//自旋锁保护
	while (locks_[index].test_and_set(std::memory_order_acquire))//自旋锁自旋等待锁，test_and_set将标志设置为true（上锁），返回之前的值。后续有锁释放后便返回false推出循环。同时上锁test_set将标志设置为true，是其他线程处于等待状态。acquire确保获取锁后能正确看到之前线程的修改
	{
		std::this_thread::yield();//添加线程让步，避免忙等待，避免过度消耗CPU
		//在循环体内，如果锁已经被占用，线程调用 yield()函数。
		//这个函数的作用是让当前线程放弃其CPU时间片，允许操作系统调度其他线程运行。这样可以减少忙等待（busy - waiting）对CPU资源的浪费
	
		//如果没有 yield()，线程会处于忙等待状态，即在一个循环中不断调用 test_and_set，这会消耗大量CPU资源，尤其是在锁被长时间持有时。
		//yield() 告诉操作系统：当前线程愿意让出CPU，以便其他线程可以运行。这减少了不必要的CPU消耗，特别是在高竞争场景下。
	}

	void* result = nullptr;
	try
	{
		//尝试从中心缓存获取内存块，//因为前面有锁的保护，因此可以使用relaxed。
		result = centralFreeList_[index].load(std::memory_order_relaxed);//load是原子类型提供的一个成员函数, 用于读取centralFreeList_[index]所存储的指针值。
		//memory_order_relaxed指定了内存顺序。这是一种最宽松的内存顺序，它只保证当前操作的原子性，不提供线程间的同步和顺序保证。
		//也就是说，它不会阻止编译器和处理器对指令进行重排，也不会强制其他线程看到这个操作时的顺序性。
		

		if (!result)
		{
			//如果中心缓存为空，从页缓存获取新的内存块
			size_t size = (index + 1) * ALIGNMENT;
			result = fetchFromPageCache(size);


			if (!result)//若result还为空，则释放锁。
			{
				locks_[index].clear(std::memory_order_release);//释放锁（解锁）
				return nullptr;//使用返回值nullptr，便于后续直接向系统申请
			}


			//将获取的内存块切分成小块
			char* start = static_cast<char*>(result);
			//size_t blockNum = (SPAN_PAGES * PageCache::PAGE_SIZE) / size; //SPAN_PAGES是该Span包含的页数，PAGE_SIZE是每页的大小，size是每个小块的大小。

			size_t totalBlocks= (SPAN_PAGES * PageCache::PAGE_SIZE) / size;
			size_t allocBlocks = std::min(batchNum, totalBlocks);

			if (allocBlocks > 1)
			{
				//确保至少有两块才构建链表
				for (size_t i = 1; i < allocBlocks; ++i)
				{
					void* current = start + (i - 1) * size;//当前小块的起始地址
					void* next = start + i * size;//下一个小块的起始地址
					*reinterpret_cast<void**>(current) = next;//在当前小块的开头存储下一块的地址
				}
				*reinterpret_cast<void**>(start + (allocBlocks - 1) * size) = nullptr;  //将最后一个小块的开头位置设置为nullptr，表示链表的末尾。

				//更新中心缓存
				//result是这块内存的起始地址（即第一个小块的地址）。而*reinterpret_cast<void**>(result)表示读取result地址处存储的值（即第一个小块中存储的下一个小块的地址，也就是第二个小块的地址）。
				//更新中心空闲链表（centralFreeList_），使其指向链表的第二个小块（因为第一个小块将被分配出去使用）。
				/*centralFreeList_[index].store(
					*reinterpret_cast<void**>(result),
					std::memory_order_release
				);*/
			}

			//构建保留在CentralCache的链表
			if (totalBlocks > allocBlocks)
			{
				void* remainStart = start + allocBlocks * size;
				for (size_t i = allocBlocks + 1; i < totalBlocks; ++i)
				{
					void* current = start + (i - 1) * size;
					void* next = start + i * size;
					*reinterpret_cast<void**>(current) = next;
				}

				*reinterpret_cast<void**>(start + (totalBlocks - 1) * size) = nullptr;
				centralFreeList_[index].store(remainStart, std::memory_order_release);
			}
		}
		//else
		//{
		//	//6.更新链表头
		//	centralFreeList_[index].store(
		//		*reinterpret_cast<void**>(result),
		//		std::memory_order_release
		//	);
		//}

		else//如果中心缓存index对应大小的内存块
		{
			//从现有链表中获取指定数量的块
			void* current = result;
			void* prev = nullptr;
			size_t count = 0;

			while (current && count < batchNum)
			{
				prev = current;
				current = *reinterpret_cast<void**>(current);
				count++;
			}
			if (prev)//当前centralFreeList_[index]链表上的内存块大于batchNum时需要用到
			{
				*reinterpret_cast<void**>(prev) = nullptr;
			}
			centralFreeList_[index].store(current, std::memory_order_release);
		}
	}

	catch (...)//捕获所有异常
	{
		//释放锁，并抛出异常
		locks_[index].clear(std::memory_order_release);
		throw;
	}

	//7.释放锁
	locks_[index].clear(std::memory_order_release);
	return result;
}



void CentralCache::returnRange(void* start, size_t size, size_t index)
{
	//当索引大于等于FREE_LIST_SIZE时，说明内存过大，应直接向系统归还
	if (!start || index >= FREE_LIST_SIZE)
	{
		return;
	}
	while (locks_[index].test_and_set(std::memory_order_acquire))
	{
		std::this_thread::yield();
	}

	try
	{
		//将归还的内存块插入到中心缓存的链表头部
		void* current = centralFreeList_[index].load(std::memory_order_relaxed);//读取当前链表头指针
		*reinterpret_cast<void**>(start) = current;//将新节点的next指针指向当前链表头。将start强转为void**（指向指针的指针）解引用后写入currunt，其中reinterpret_cast是强制类型转换运算符。相当于start->next=current
		centralFreeList_[index].store(start, std::memory_order_release);//原子更新链表头为新节点
	}
	catch (...)
	{
		locks_[index].clear(std::memory_order_release);
		throw;
	}
	locks_[index].clear(std::memory_order_release);
}

void* CentralCache::fetchFromPageCache(size_t size)
{
	//1.计算实际需要的页数
	size_t numPages = (size + PageCache::PAGE_SIZE - 1) / PageCache::PAGE_SIZE;

	//2.根据大小决定分配策略
	if (size <= SPAN_PAGES * PageCache::PAGE_SIZE)
	{
		//小于等于32KB的请求，使用固定8页
		return PageCache:: getInstance().allocateSpan(SPAN_PAGES);
	}
	else
	{
		//大于32KB的请求，按实际需求分配
		return PageCache::getInstance().allocateSpan(numPages);
	}
}