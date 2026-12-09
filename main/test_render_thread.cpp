#include <lib/base/ebase.h>
#include <lib/gdi/grc.h>

#include <atomic>
#include <cassert>
#include <stdexcept>
#include <thread>
#include <vector>

namespace
{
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

	bool caught = false;
	try
	{
		rc->invoke([]() { throw std::runtime_error("test"); });
	}
	catch (const std::runtime_error &)
	{
		caught = true;
	}
	assert(caught);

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
	rc = nullptr;
}
