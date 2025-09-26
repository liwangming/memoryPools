#include<map>
#include<mutex>
//class PageCache {
//
//public:
//
//	static PageCache& getInstance() {
//		static PageCache instance;
//		return instance;
//	}
//
//	static const size_t PAGE_SIZE =4096;//4k页大小
//
//
//
//	void* allocateSpan(size_t SPAN_PAGES)
//	{
//		return new(void*);
//	}
//};

class PageCache
{
public:
	static const size_t PAGE_SIZE = 4096;//4k页大小

	static PageCache& getInstance()
	{
		static PageCache instance;
		return instance;
	}

	//内存分配流程
	//分配指定页数的span
	void* allocateSpan(size_t numPages);

	//释放span
	void deallocateSpan(void* ptr, size_t numPages);


private:

	PageCache() = default;
	//向系统申请内存
	void* systemAlloc(size_t numPages);

private:
	struct Span
	{
		void* pageAddr;//页起始位置(内存地址，使用时需转换成具体类型（char*）)。void*无类型信息，不能直接解引用或运算
		size_t numPages;//页数
		Span* next;//链表指针，指向下一个Span的指针
	};

	//核心数据结构
	//页数（numPages）->链表指针（Span*)
	std::map<size_t, Span*>freeSpans_;//按页管理空闲span，不同页数对应不同Span链表

	//分配内存地址（pageAddr）->链表指针（Span*）
	//记录所有已分配的内存，无论空闲的还是被占用的。被占用的回收时会插入到空闲链表中。
	std::map<void*, Span*> spanMap_;//管理已分配内存，用于内存回收（页号到sapn的映射）
	std::mutex mutex_;//自定义变量名，后续使用时可使用mutex_ 调用互斥锁

	
};



//	指针类型	是否存储地址	是否携带类型信息	是否可直接操作
//	void*         yes	             no	                  no
//	int*/char*    yes	             yes	              yes