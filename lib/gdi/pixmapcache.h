#ifndef __pixmapcache_h
#define __pixmapcache_h

#include <lib/gdi/gpixmap.h>
#ifndef SWIG
#include <string>
#endif

#ifndef __GLIBC__
#include <sys/types.h>
#endif

void clearPixmapCache();

#ifndef SWIG

class PixmapCache
{
private:
	static uint MaximumSize;
public:
	static void PixmapDisposed(gPixmap *pixmap);
	static gPixmap* Get(const char *filename, const std::string &variant = std::string());
	static void Set(const char *filename, gPixmap *pixmap, const std::string &variant = std::string());
};

#endif

#endif
