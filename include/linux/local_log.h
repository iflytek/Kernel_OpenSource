#ifndef __IF_LOCAL_DEBUG__
#define __IF_LOCAL_DEBUG__

#ifdef local_dbg
#undef local_dbg
#endif

#define IF_LOCAL_DEBUG		1
#if IF_LOCAL_DEBUG
#define local_dbg		pr_debug
#else
#define local_dbg		pr_info
#endif /* IF_LOCAL_DEBUG */

#endif /* __IF_LOCAL_DEBUG__ */
