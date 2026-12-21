#include <lib/base/init.h>
#include <lib/base/init_num.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

int debugLvl = -1;

void eDebugImpl(int, const char *format, ...)
{
	va_list args;
	va_start(args, format);
	std::vfprintf(stderr, format, args);
	std::fputc('\n', stderr);
	va_end(args);
}

static std::vector<std::string> events;
static bool startupSucceeded;
static bool consumerSawFailure;

static void check(bool condition, const char *message)
{
	if (!condition)
	{
		std::fprintf(stderr, "graphics initialization test: %s\n", message);
		std::exit(1);
	}
}

struct Framebuffer
{
	Framebuffer() { events.push_back("framebuffer start"); }
	~Framebuffer() { events.push_back("framebuffer stop"); }
};

struct Font
{
	Font() { events.push_back("font start"); }
	~Font() { events.push_back("font stop"); }
};

struct RenderThread
{
	RenderThread() { events.push_back("render start"); }
	~RenderThread() { events.push_back("render stop"); }
};

struct FailedBackend
{
	FailedBackend()
	{
		events.push_back("backend failed");
		startupSucceeded = false;
	}
};

struct LaterConsumer
{
	LaterConsumer()
	{
		events.push_back("consumer start");
		consumerSawFailure = !startupSucceeded;
	}
};

static void testRunlevels(bool fontFirst)
{
	events.clear();
	std::unique_ptr<eAutoInitP0<Framebuffer> > framebuffer;
	std::unique_ptr<eAutoInitP0<Font> > font;
	if (fontFirst)
		font.reset(new eAutoInitP0<Font>(eAutoInitNumbers::graphic - 1, "mock font"));
	framebuffer.reset(new eAutoInitP0<Framebuffer>(eAutoInitNumbers::graphic - 1, "mock framebuffer"));
	if (!fontFirst)
		font.reset(new eAutoInitP0<Font>(eAutoInitNumbers::graphic - 1, "mock font"));
	eAutoInitP0<RenderThread> render(eAutoInitNumbers::graphic, "mock render thread");
	eInit init;

	eInit::setRunlevel(eAutoInitNumbers::graphic - 1);
	const std::vector<std::string> lowerStart = fontFirst
		? std::vector<std::string>{"font start", "framebuffer start"}
		: std::vector<std::string>{"framebuffer start", "font start"};
	check(events == lowerStart, "unexpected graphic-1 startup order");

	eInit::setRunlevel(eAutoInitNumbers::main);
	std::vector<std::string> expected = lowerStart;
	expected.push_back("render start");
	check(events == expected, "render thread did not start after graphic-1");

	eInit::setRunlevel(eAutoInitNumbers::graphic - 1);
	expected.push_back("render stop");
	check(events == expected, "render thread did not stop before graphic-1");

	eInit::setRunlevel(-1);
	if (fontFirst)
	{
		expected.push_back("font stop");
		expected.push_back("framebuffer stop");
	}
	else
	{
		expected.push_back("framebuffer stop");
		expected.push_back("font stop");
	}
	check(events == expected, "unexpected same-level shutdown order");
}

static void testReportedFailure()
{
	events.clear();
	startupSucceeded = true;
	consumerSawFailure = false;
	eAutoInitP0<FailedBackend> backend(eAutoInitNumbers::graphic - 1, "mock failed backend");
	eAutoInitP0<LaterConsumer> consumer(eAutoInitNumbers::graphic, "mock later consumer");
	eInit init;

	eInit::setRunlevel(eAutoInitNumbers::main);
	check(events == std::vector<std::string>{"backend failed", "consumer start"},
		"runlevels did not continue after a reported component failure");
	check(consumerSawFailure, "consumer did not observe the simulated startup failure");
	eInit::setRunlevel(-1);
}

int main()
{
	testRunlevels(false);
	testRunlevels(true);
	testReportedFailure();
	std::puts("Isolated eInit graphics lifecycle test passed (mock components)");
	return 0;
}
