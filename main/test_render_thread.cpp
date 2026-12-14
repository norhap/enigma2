#include <lib/base/ebase.h>
#include <lib/gdi/grc.h>

#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <thread>
#include <vector>

std::size_t externalOpcodeSize();
std::size_t externalOpcodePayloadOffset();
std::size_t externalPainterSize();
std::size_t externalDCSize();
std::size_t legacyDCSize();
gDC *createLegacyDC(bool *destroyed);
unsigned int legacyDCCalls(gDC *dc);
void legacyDispatch(gDC *dc);
void legacyRelease(gDC *dc);

#ifdef ENABLE_GLES_SHADERS
void testEglContext();
void testEglPresenter(gRC &rc);
void testFramebufferFallback();
#endif
#ifdef ENABLE_EGL_NATIVE_TESTS
void testEglNative(gRC &rc);
#endif

namespace
{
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

class TestDC : public gDC
{
public:
	int calls = 0;

	void exec(const gOpcode *opcode) override
	{
		assert(opcode->opcode == gOpcode::flush);
		++calls;
	}
};
}

void testRenderThread()
{
	assert(externalOpcodeSize() == sizeof(gOpcode));
	assert(externalOpcodePayloadOffset() == offsetof(gOpcode, parm));
	assert(externalPainterSize() == sizeof(gPainter));
	assert(externalDCSize() == sizeof(gDC));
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

	eApplication app;
	ePtr<gRC> rc = new gRC;
	ePtr<TestDC> dc = new TestDC;
	const pthread_t caller = pthread_self();
	pthread_t renderer;
	int value = 0;

	rc->invoke([&]() {
		renderer = pthread_self();
		assert(!pthread_equal(caller, renderer));
		value = 1;
		rc->invoke([&]() {
			assert(pthread_equal(renderer, pthread_self()));
			value = 2;
		});
	});
	assert(value == 2);

	gOpcode flush;
	flush.opcode = gOpcode::flush;
	flush.dc = dc.grabRef();
	rc->submit(flush);
	rc->invoke([&]() { assert(dc->calls == 1); });

	std::atomic<int> count{0};
	std::vector<std::thread> threads;
	for (int i = 0; i < 4; ++i)
		threads.emplace_back([&]() {
			for (int j = 0; j < 20; ++j)
				rc->invoke([&]() { ++count; });
		});
	for (auto &thread : threads)
		thread.join();
	assert(count == 80);
#ifdef ENABLE_GLES_SHADERS
	rc->invoke([]() { testEglContext(); });
	testEglPresenter(*rc);
	testFramebufferFallback();
#endif
#ifdef ENABLE_EGL_NATIVE_TESTS
	if (std::getenv("E2EGL_TEST_NATIVE_WINDOW"))
		testEglNative(*rc);
#endif
	rc = nullptr;
}
