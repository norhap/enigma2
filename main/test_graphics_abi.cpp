#include <lib/gdi/grc.h>

#include <cassert>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>

namespace
{
template<typename Function>
Function loadPluginFunction(void *handle, const char *name)
{
	dlerror();
	void *symbol = dlsym(handle, name);
	const char *error = dlerror();
	if (error)
	{
		std::fprintf(stderr, "Cannot load legacy ABI symbol %s: %s\n", name, error);
		std::abort();
	}
	return reinterpret_cast<Function>(symbol);
}

class CurrentAbiDC : public gDC
{
	bool *destroyed;

public:
	mutable unsigned int calls = 0;
	explicit CurrentAbiDC(bool *destroyed) : destroyed(destroyed) {}
	~CurrentAbiDC() override { *destroyed = true; }
	void exec(const gOpcode *) override { calls |= 1; }
	eSize size() override { calls |= 2; return eSize(123, 45); }
	int islocked() const override { calls |= 4; return 7; }
	bool isHardwareAccelerated() const override { calls |= 8; return true; }
	void renderGlyph(const ePoint &, gPixmap *, const gRGB &, const gRegion *) override { calls |= 16; }
	void enableSpinner() override { calls |= 32; }
	void disableSpinner() override { calls |= 64; }
	void incrementSpinner() override { calls |= 128; }
	void setSpinner(eRect, ePtr<gPixmap> *, int) override { calls |= 256; }
};
}

void testGraphicsABI(const char *pluginPath)
{
	void *handle = dlopen(pluginPath, RTLD_NOW | RTLD_LOCAL);
	if (!handle)
	{
		std::fprintf(stderr, "Cannot load legacy ABI plugin %s: %s\n", pluginPath, dlerror());
		std::abort();
	}
	const auto legacyDCSize = loadPluginFunction<std::size_t (*)()>(handle, "legacyDCSize");
	const auto createLegacyDC = loadPluginFunction<gDC *(*)(bool *)>(handle, "createLegacyDC");
	const auto legacyDCCalls = loadPluginFunction<unsigned int (*)(gDC *)>(handle, "legacyDCCalls");
	const auto legacyDispatch = loadPluginFunction<void (*)(gDC *)>(handle, "legacyDispatch");
	const auto legacyRelease = loadPluginFunction<void (*)(gDC *)>(handle, "legacyRelease");
	assert(legacyDCSize() == sizeof(gDC));

	bool destroyed = false;
	gDC *legacy = createLegacyDC(&destroyed);
	legacy->exec(nullptr);
	assert(legacy->size() == eSize(123, 45));
	assert(legacy->islocked() == 7);
	assert(legacy->isHardwareAccelerated());
	legacy->renderGlyph(ePoint(0, 0), nullptr, gRGB(0, 0, 0), nullptr);
	legacy->enableSpinner();
	legacy->disableSpinner();
	legacy->incrementSpinner();
	legacy->setSpinner(eRect(0, 0, 1, 1), nullptr, 0);
	assert(legacyDCCalls(legacy) == 511);
	legacy->AddRef();
	legacy->Release();
	assert(destroyed);

	destroyed = false;
	CurrentAbiDC *current = new CurrentAbiDC(&destroyed);
	legacyDispatch(current);
	assert(current->calls == 511);
	legacyRelease(current);
	assert(destroyed);
	if (dlclose(handle))
	{
		std::fprintf(stderr, "Cannot close legacy ABI plugin: %s\n", dlerror());
		std::abort();
	}
}
