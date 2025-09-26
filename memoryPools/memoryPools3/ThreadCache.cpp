#include"ThreadCache.h"

void* ThreadCache::allocate(size_t size)
{
	//处理0大小的分配请求
	if (size == 0)
	{
		size = ALIGNMENT;//至少分配一个对齐大小
	}

	if (size > MAX_BYTES)
	{
		//大对象直接从系统分配
		return malloc(size);
	}

	size_t index = SizeClass::getIndex(size);


	//检查线程本地自由链表
	//如果freeList_[index]不为空，表示该链表中有可用内存块
	if (void* ptr = freeList_[index])
	{
		freeList_[index] = *reinterpret_cast<void**>(ptr);//将freeList_[index]指向内存块的下一个内存块地址（取决于内存块的实现）
		return ptr;
	}

	//如果线程本地自由链表为空，则从中心缓存获取一批内存
	return fetchFromCentralCache(index);

}

void ThreadCache::deallocate(void* ptr, size_t size)
{
	//大对象直接返回系统
	if (size > MAX_BYTES)
	{
		free(ptr);
		return;
	}

	//计算索引并插入到对应自由链表头部
	size_t index = SizeClass::getIndex(size);
	*reinterpret_cast<void**>(ptr) = freeList_[index];
	freeList_[index] = ptr;
}

class SizeClass {
public:
	static size_t getIndex(size_t size) {
		return size;
	}
	//friend ThreadCache;
};


//void* ThreadCache::fetchFromCentralCache(size_t index)
//{
//	//从中心缓存获取一批内存
//	void* result = CentralCache::getInstance().fetchRange(index);
//
//	if (!result) {
//		return nullptr;
//	}
//
//	//取出一个返回给用户，剩下的放入自由链表
//	void* next = *reinterpret_cast<void**>(result);
//	freeList_[index] = next;
//
//	return result;
//}

//改进
void* ThreadCache::fetchFromCentralCache(size_t index)
{
	
	size_t size = (index + 1) * ALIGNMENT;
	//根据对象内存大小计算批量获取的数量
	size_t batchNum = getBatchNum(size);
	
	//从中心缓存获取一批内存
	//void* result = CentralCache::getInstance().fetchRange(index);
	
	void* start = CentralCache::getInstance().fetchRange(index, batchNum);

	if (!start)
	{
		return nullptr;
	}


	//取出一个返回给用户，剩下的放入自由链表
	void* result = start;
	
	if (batchNum > 1)//batchNum>1放入空闲链表，否则不放入（batchNum==1表示申请的内存超过（1024）），超过1024即1KB的不放入空闲链表。
	{
		freeList_[index] = *reinterpret_cast<void**>(start);
	}
	return result;

	//版本二代码
	//取出一个返回给用户，剩下的放入自由链表
	//void* next = *reinterpret_cast<void**>(result);
	/*freeList_[index] = next;
	return result;*/
}

//计算批量获取内存块的数量
size_t ThreadCache::getBatchNum(size_t size)
{
	//基准：每次批量获取不超过4KB内存
	constexpr size_t MAX_BATCH_SIZE = 4 * 1024;//4KB

	//根据对象大小设置合理的基准批量数
	size_t baseNum;
	if (size <= 32) baseNum = 64;//64*32=2KB
	else if (size <= 64) baseNum = 32;//32*64=2KB
	else if (size <= 128) baseNum = 16;
	else if (size <= 256) baseNum = 8;
	else if (size <= 512) baseNum = 4;
	else if (size <= 1024) baseNum = 2;
	else baseNum = 1;//大于1024的对象每次只从中心缓存取一个。

	//计算最大批量数
	size_t maxNum = std::max(size_t(1), MAX_BATCH_SIZE / size);

	//取最小值，但确保至少返回1。
	return std::max(sizeof(1), std::min(maxNum, baseNum));
}


void ThreadCache::returnToCentralCache(void* start, size_t size, size_t bytes)
{
	//根据大小计算对应的索引
	size_t index = SizeClass::getIndex(size);

	//计算要归还内存块数量
	size_t batchNum = size / bytes;
	if (batchNum <= 1)return;//如果只有一个块，则不归还

	//将内存串成链表
	char* current = static_cast<char*>(start);
	//删除未使用的变量end
	//char* end =current+(batch -1)*bytes;

	//保留一部分在ThreadCache中（比如保留1/4）
	size_t keepNum = std::max(batchNum / 4, size_t(1));
	size_t returnNum = batchNum - keepNum;

	//计算要保留的最后一个节点位置
	char* splitNode = current + (keepNum - 1) * bytes;

	//将要返回1部分和要保留的部分断开
	void* nextNode = *reinterpret_cast<void**>(splitNode);
	*reinterpret_cast<void**>(splitNode) = nullptr;//断开连接

	//更新ThreadCache的空闲链表
	freeList_[index] = start;

	//将剩余部分返回给CentralCache
	if (returnNum > 0)
	{
		char* returnStart = static_cast<char*>(nextNode);
		CentralCache::getInstance().returnRange(returnStart, returnNum * bytes, index);
	}

}

