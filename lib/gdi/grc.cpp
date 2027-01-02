#include <unistd.h>
#include <cstdlib>
#include <fstream>
#include <future>
#include <memory>
#include <lib/gdi/grc.h>
#include <lib/gdi/font.h>
#include <lib/base/init.h>
#include <lib/base/init_num.h>
#include <lib/base/esimpleconfig.h>
#include <lib/gdi/ganimation.h>
#include <lib/gdi/egl/gselectionmotion.h>
#ifdef ENABLE_GLES_SHADERS
#include <lib/gdi/egl/gegl_dc.h>
#include <mutex>
#include <unordered_map>
#endif
#ifdef USE_LIBVUGLES2
#include <vuplus_gles.h>
#endif

//#define GFX_DEBUG_DRAWRECT

#ifdef GFX_DEBUG_DRAWRECT
#include "../base/benchmark.h"
#endif

struct gRenderInvocation
{
	std::function<void()> function;
	std::promise<void> completion;
	bool wake = true;
	bool painter = false;
};

#ifdef ENABLE_GLES_SHADERS
namespace
{
struct EGLPainterRegistry
{
	std::mutex mutex;
	std::unordered_map<gDC *, gEGLDC *> contexts;
	std::unordered_map<const gPainter *, std::uint64_t> painters;
};

EGLPainterRegistry &eglPainterRegistry()
{
	static EGLPainterRegistry registry;
	return registry;
}

// Render thread only. gMainDC::getInstance() must not be used here: another thread can
// still be constructing that DC without holding a reference, and releasing ours would delete it.
ePtr<gEGLDC> mainEGLDC()
{
	auto &registry = eglPainterRegistry();
	std::lock_guard<std::mutex> guard(registry.mutex);
	for (const auto &entry : registry.contexts)
		if (entry.second->isRegisteredMain())
			return ePtr<gEGLDC>(entry.second);
	return ePtr<gEGLDC>();
}

bool synchronizeEGLContexts()
{
	ePtr<gEGLDC> context = mainEGLDC();
	return !context || context->syncForExternalAccess();
}

unsigned long long selectionDeadline()
{
	ePtr<gEGLDC> context = mainEGLDC();
	return context ? context->selectionDeadline() : 0;
}

void advanceSelection(unsigned long long nowUs)
{
	ePtr<gEGLDC> context = mainEGLDC();
	if (context)
		context->advanceSelectionMotion(nowUs);
}

}

gEGLDC *findEGLDC(gDC *dc)
{
	auto &registry = eglPainterRegistry();
	std::lock_guard<std::mutex> guard(registry.mutex);
	auto it = registry.contexts.find(dc);
	return it == registry.contexts.end() ? nullptr : it->second;
}

void registerEGLDC(gEGLDC *dc)
{
	auto &registry = eglPainterRegistry();
	std::lock_guard<std::mutex> guard(registry.mutex);
	registry.contexts.emplace(dc, dc);
}

void unregisterEGLDC(gEGLDC *dc)
{
	auto &registry = eglPainterRegistry();
	std::lock_guard<std::mutex> guard(registry.mutex);
	registry.contexts.erase(dc);
}
#endif

#ifndef SYNC_PAINT
void *gRC::thread_wrapper(void *ptr)
{
	return ((gRC *)ptr)->thread();
}
#endif

gRC *gRC::instance = 0;

gRC::gRC() : rp(0), wp(0)
#ifdef SYNC_PAINT
			 ,
			 m_notify_pump(eApp, 0, "gRC")
#else
			 ,
			 m_notify_pump(eApp, 1, "gRC")
#endif
			 ,
			 m_spinner_enabled(0), m_spinneronoff(1), m_prev_idle_count(0) // NOSONAR
{
	ASSERT(!instance);
	instance = this;
	CONNECT(m_notify_pump.recv_msg, gRC::recv_notify);
#ifndef SYNC_PAINT
	pthread_mutex_init(&mutex, 0);
	pthread_cond_init(&cond, 0);
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	if (pthread_attr_setstacksize(&attr, 2048 * 1024) != 0)
		eDebug("[gRC] Error: pthread_attr_setstacksize failed!");
	int res = pthread_create(&the_thread, &attr, thread_wrapper, this);
	pthread_attr_destroy(&attr);
	if (res)
		eFatal("[gRC] Error: Thread couldn't be created!");
	else
		eDebug("[gRC] Thread created successfully.");
#endif
}

#ifdef CONFIG_ION
void gRC::lock()
{
#ifndef SYNC_PAINT
	pthread_mutex_lock(&mutex);
#endif
}

void gRC::unlock()
{
#ifndef SYNC_PAINT
	pthread_mutex_unlock(&mutex);
#endif
}
#endif

DEFINE_REF(gRC);

gRC::~gRC()
{
	instance = 0;
	gOpcode o;
	o.opcode = gOpcode::shutdown;
	submit(o);
#ifndef SYNC_PAINT
	eDebug("[gRC] Waiting for gRC thread shutdown.");
	pthread_join(the_thread, 0);
	eDebug("[gRC] Thread has finished.");
#endif
}

void gRC::submit(const gOpcode &o)
{
	while (1)
	{
#ifndef SYNC_PAINT
		pthread_mutex_lock(&mutex);
#endif
		int tmp = wp + 1;
		if (tmp == MAXSIZE)
			tmp = 0;
		if (tmp == rp)
		{
#ifndef SYNC_PAINT
			pthread_cond_signal(&cond); // wakeup gdi thread
			pthread_mutex_unlock(&mutex);
#else
			thread();
#endif
			// eDebug("[gRC] Render buffer full.");
			// fflush(stdout);
			usleep(1000); // wait 1 msec
			continue;
		}
		int free = rp - wp;
		if (free <= 0)
			free += MAXSIZE;
		queue[wp++] = o;
		if (wp == MAXSIZE)
			wp = 0;
		if (o.opcode == gOpcode::flush || o.opcode == gOpcode::shutdown || o.opcode == gOpcode::notify ||
			(o.opcode == gOpcode::invoke && o.parm.invoke->wake))
#ifndef SYNC_PAINT
			pthread_cond_signal(&cond); // wakeup gdi thread
		pthread_mutex_unlock(&mutex);
#else
			thread(); // paint
#endif
		break;
	}
}

void gRC::invoke(const std::function<void()> &function)
{
#ifndef SYNC_PAINT
	if (pthread_equal(pthread_self(), the_thread))
	{
#ifdef ENABLE_GLES_SHADERS
		if (!synchronizeEGLContexts()) {
			eFatal("[gRC] cannot synchronize EGL pixmap for render callback");
			std::abort();
		}
#endif
		function();
		return;
	}
#endif
	std::unique_ptr<gRenderInvocation> task(new gRenderInvocation{function, std::promise<void>()});
	std::future<void> result = task->completion.get_future();
	gOpcode op;
	op.opcode = gOpcode::invoke;
	op.dc = nullptr;
	op.parm.invoke = task.release();
	submit(op);
	result.get();
}

bool gRC::tryInvokeAsync(const std::function<void()> &function)
{
#ifdef SYNC_PAINT
	(void) function;
	return false;
#else
	if (!function)
		return false;
	std::unique_ptr<gRenderInvocation> task(new gRenderInvocation{function, std::promise<void>()});
	if (pthread_mutex_trylock(&mutex) != 0)
		return false;
	int next = wp + 1;
	if (next == MAXSIZE)
		next = 0;
	if (next == rp) {
		pthread_mutex_unlock(&mutex);
		return false;
	}
	gOpcode op;
	op.opcode = gOpcode::invoke;
	op.dc = nullptr;
	op.parm.invoke = task.release();
	queue[wp] = op;
	wp = next;
	pthread_cond_signal(&cond);
	pthread_mutex_unlock(&mutex);
	return true;
#endif
}

void *gRC::thread()
{
	int need_notify = 0;
#ifdef USE_LIBVUGLES2
	if (gles_open())
	{
		gles_state_open();
		gles_viewport(720, 576, 720 * 4);
	}
#endif
#ifndef SYNC_PAINT
	while (1)
	{
#else
	while (rp != wp)
	{
#endif
#ifndef SYNC_PAINT
		pthread_mutex_lock(&mutex);
#endif
		if (rp != wp)
		{
			/* make sure the spinner is not displayed when something is painted */
			disableSpinner();

			gOpcode o(queue[rp++]);
			if (rp == MAXSIZE)
				rp = 0;
#ifndef SYNC_PAINT
			pthread_mutex_unlock(&mutex);
#endif
			if (o.opcode == gOpcode::shutdown)
				break;
			else if (o.opcode == gOpcode::notify)
				need_notify = 1;
			else if (o.opcode == gOpcode::invoke)
			{
				std::unique_ptr<gRenderInvocation> task(o.parm.invoke);
#ifdef ENABLE_GLES_SHADERS
				if (!task->painter && !synchronizeEGLContexts()) {
					eFatal("[gRC] cannot synchronize EGL pixmap for render callback");
					std::abort();
				}
#endif
				task->function();
				task->completion.set_value();
			}
			else if (o.opcode == gOpcode::setCompositing)
			{
				m_compositing = o.parm.setCompositing;
				m_compositing->Release();
			}
			else if (o.dc)
			{
#ifdef ENABLE_GLES_SHADERS
				gEGLDC *egl = findEGLDC(o.dc);
				if (egl)
					egl->discardUntracked(&o);
				else
#endif
				o.dc->exec(&o);
				// o.dc is a gDC* filled with grabref... so we must release it here
				o.dc->Release();
			}
		}
		else
		{
			if (need_notify)
			{
				need_notify = 0;
				m_notify_pump.send(1);
			}
#ifndef SYNC_PAINT
			while (rp == wp)
			{
#ifdef ENABLE_GLES_SHADERS
				const unsigned long long frameDeadline = selectionDeadline();
				const unsigned long long nowUs = frameDeadline ? gAnimationNowUs() : 0;
				if (frameDeadline && nowUs >= frameDeadline)
				{
					pthread_mutex_unlock(&mutex);
					advanceSelection(nowUs);
					pthread_mutex_lock(&mutex);
					continue;
				}
#endif

				/* when the main thread is non-idle for a too long time without any display output,
				   we want to display a spinner. */
				struct timespec timeout = {};
				clock_gettime(CLOCK_REALTIME, &timeout);
				unsigned long long waitUs = m_spinner_enabled ? 100000ULL : 2000000ULL;
#ifdef ENABLE_GLES_SHADERS
				const bool frameFirst = frameDeadline && frameDeadline - nowUs < waitUs;
				if (frameFirst)
					waitUs = frameDeadline - nowUs;
#endif
				timeout.tv_sec += static_cast<time_t>(waitUs / 1000000ULL);
				timeout.tv_nsec += static_cast<long>((waitUs % 1000000ULL) * 1000ULL);
				if (timeout.tv_nsec >= 1000000000L)
				{
					timeout.tv_nsec -= 1000000000L;
					++timeout.tv_sec;
				}

				int idle = 1;

				if (pthread_cond_timedwait(&cond, &mutex, &timeout) == ETIMEDOUT)
				{
#ifdef ENABLE_GLES_SHADERS
					if (frameFirst)
						continue;
#endif
					if (eApp && !eApp->isIdle())
					{
						int idle_count = eApp->idleCount();
						if (idle_count == m_prev_idle_count)
							idle = 0;
						else
							m_prev_idle_count = idle_count;
					}
				}

				if (!idle)
				{
					if (!m_spinner_enabled)
					{
						eDebug("[gRC] Warning: Main thread is busy, displaying spinner!");
						std::ofstream dummy("/tmp/doPythonStackTrace");
						dummy.close();
					}
					enableSpinner();
				}
				else
					disableSpinner();
			}
			pthread_mutex_unlock(&mutex);
#endif
		}
	}
#ifdef USE_LIBVUGLES2
	gles_state_close();
	gles_close();
#endif
#ifndef SYNC_PAINT
	pthread_exit(0);
#endif
	return 0;
}

void gRC::recv_notify(const int &i)
{
	notify();
}

gRC *gRC::getInstance()
{
	return instance;
}

void gRC::enableSpinner()
{
	if (!m_spinner_dc)
	{
		eDebug("[gRC] enableSpinner Error: No spinner DC!");
		return;
	}

	if (m_spinneronoff)
	{
		gOpcode o;
		o.opcode = m_spinner_enabled ? gOpcode::incrementSpinner : gOpcode::enableSpinner;
		m_spinner_dc->exec(&o);
		o.opcode = gOpcode::flush;
		m_spinner_dc->exec(&o);
	}
	m_spinner_enabled = 1;
}

void gRC::disableSpinner()
{
	if (!m_spinner_enabled)
		return;

	if (!m_spinner_dc)
	{
		eDebug("[gRC] disableSpinner Error: No spinner DC!");
		return;
	}

	m_spinner_enabled = 0;

	gOpcode o;
	o.opcode = gOpcode::disableSpinner;
	m_spinner_dc->exec(&o);
	o.opcode = gOpcode::flush;
	m_spinner_dc->exec(&o);
}

static int gPainter_instances;

gPainter::gPainter(gDC *dc, eRect rect) : m_dc(dc), m_rc(gRC::getInstance())
{
#ifdef ENABLE_GLES_SHADERS
	auto &registry = eglPainterRegistry();
	std::lock_guard<std::mutex> guard(registry.mutex);
	auto it = registry.contexts.find(dc);
	if (it != registry.contexts.end())
		registry.painters.emplace(this, it->second->drawingGeneration());
#endif
	//	ASSERT(!gPainter_instances);
	gPainter_instances++;
	//	begin(rect);
}

gPainter::~gPainter()
{
	end();
#ifdef ENABLE_GLES_SHADERS
	auto &registry = eglPainterRegistry();
	std::lock_guard<std::mutex> guard(registry.mutex);
	registry.painters.erase(this);
#endif
	gPainter_instances--;
}

void gPainter::submit(gOpcode &opcode)
{
#ifdef ENABLE_GLES_SHADERS
	gEGLDC *egl = nullptr;
	std::uint64_t generation = 0;
	bool registered = false;
	if (opcode.dc && opcode.opcode != gOpcode::notify) {
		auto &registry = eglPainterRegistry();
		std::lock_guard<std::mutex> guard(registry.mutex);
		auto context = registry.contexts.find(opcode.dc);
		if (context != registry.contexts.end()) {
			egl = context->second;
			auto painter = registry.painters.find(this);
			if (painter != registry.painters.end()) {
				generation = painter->second;
				registered = true;
			}
		}
	}
	if (egl) {
		const gOpcode queued = opcode;
		std::unique_ptr<gRenderInvocation> task(new gRenderInvocation{
			[egl, queued, generation, registered]() {
				if (registered)
					egl->execPainter(&queued, generation);
				else
					egl->discardUntracked(&queued);
				queued.dc->Release();
			}, std::promise<void>(), opcode.opcode == gOpcode::flush, true});
		gOpcode wrapped;
		wrapped.opcode = gOpcode::invoke;
		wrapped.dc = nullptr;
		wrapped.parm.invoke = task.release();
		m_rc->submit(wrapped);
		return;
	}
#endif
	m_rc->submit(opcode);
}

void gPainter::setBackgroundColor(const gColor &color)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setBackgroundColor;
	o.dc = m_dc.grabRef();
	o.parm.setColor = new gOpcode::para::psetColor;
	o.parm.setColor->color = color;

	submit(o);
}

void gPainter::setForegroundColor(const gColor &color)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setForegroundColor;
	o.dc = m_dc.grabRef();
	o.parm.setColor = new gOpcode::para::psetColor;
	o.parm.setColor->color = color;

	submit(o);
}

void gPainter::setBackgroundColor(const gRGB &color)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setBackgroundColorRGB;
	o.dc = m_dc.grabRef();
	o.parm.setColorRGB = new gOpcode::para::psetColorRGB;
	o.parm.setColorRGB->color = color;

	submit(o);
}

void gPainter::setForegroundColor(const gRGB &color)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setForegroundColorRGB;
	o.dc = m_dc.grabRef();
	o.parm.setColorRGB = new gOpcode::para::psetColorRGB;
	o.parm.setColorRGB->color = color;

	submit(o);
}

void gPainter::setGradient(const std::vector<gRGB> &colors, uint8_t orientation, bool alphablend, int fullSize)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setGradient;
	o.dc = m_dc.grabRef();
	o.parm.gradient = new gOpcode::para::pgradient;
	o.parm.gradient->colors = colors;
	o.parm.gradient->orientation = orientation;
	o.parm.gradient->alphablend = alphablend;
	o.parm.gradient->fullSize = fullSize;
	submit(o);
}

void gPainter::setRadius(int radius, uint8_t edges)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setRadius;
	o.dc = m_dc.grabRef();
	o.parm.radius = new gOpcode::para::pradius;
	o.parm.radius->radius = radius;
	o.parm.radius->edges = edges;
	submit(o);
}

void gPainter::setBorder(const gRGB &borderColor, int width)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setBorder;
	o.dc = m_dc.grabRef();
	o.parm.border = new gOpcode::para::pborder;
	o.parm.border->color = borderColor;
	o.parm.border->width = width;
	submit(o);
}

void gPainter::setFont(gFont *font)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setFont;
	o.dc = m_dc.grabRef();
	font->AddRef();
	o.parm.setFont = new gOpcode::para::psetFont;
	o.parm.setFont->font = font;

	submit(o);
}

void gPainter::renderText(const eRect &pos, const std::string &string, int flags, gRGB bordercolor, int border, int markedpos, int *offset, int tabwidth)
{
	renderText(pos, string, flags, bordercolor, border, markedpos, std::shared_ptr<int>(std::shared_ptr<int>(), offset), tabwidth);
}

void gPainter::renderText(const eRect &pos, const std::string &string, int flags, gRGB bordercolor, int border, int markedpos, const std::shared_ptr<int> &offset, int tabwidth)
{
	if (string.empty())
		return;
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::renderText;
	o.dc = m_dc.grabRef();
	o.parm.renderText = new gOpcode::para::prenderText;
	o.parm.renderText->area = pos;
	o.parm.renderText->text = strdup(string.c_str());
	o.parm.renderText->flags = flags;
	o.parm.renderText->border = border;
	o.parm.renderText->bordercolor = bordercolor;
	o.parm.renderText->markedpos = markedpos;
	o.parm.renderText->offset = offset.get();
	o.parm.renderText->offsetOwner = offset;
	o.parm.renderText->tabwidth = tabwidth;
	if (markedpos >= 0)
		o.parm.renderText->scrollpos = eSimpleConfig::getInt("config.usage.cursorscroll");
	submit(o);
}

void gPainter::renderPara(eTextPara *para, ePoint offset)
{
	if (m_dc->islocked())
		return;
	ASSERT(para);
	gOpcode o;
	o.opcode = gOpcode::renderPara;
	o.dc = m_dc.grabRef();
	o.parm.renderPara = new gOpcode::para::prenderPara;
	o.parm.renderPara->offset = offset;

	para->AddRef();
	o.parm.renderPara->textpara = para;
	submit(o);
}

void gPainter::fill(const eRect &area)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::fill;

	o.dc = m_dc.grabRef();
	o.parm.fill = new gOpcode::para::pfillRect;
	o.parm.fill->area = area;
	submit(o);
}

void gPainter::fill(const gRegion &region)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::fillRegion;

	o.dc = m_dc.grabRef();
	o.parm.fillRegion = new gOpcode::para::pfillRegion;
	o.parm.fillRegion->region = region;
	submit(o);
}

void gPainter::clear()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::clear;
	o.dc = m_dc.grabRef();
	o.parm.fill = new gOpcode::para::pfillRect;
	o.parm.fill->area = eRect();
	submit(o);
}

void gPainter::blitScale(gPixmap *pixmap, const eRect &pos, const eRect &clip, int flags, int aflags)
{
	blit(pixmap, pos, clip, flags | aflags);
}

void gPainter::blit(gPixmap *pixmap, ePoint pos, const eRect &clip, int flags)
{
	blit(pixmap, eRect(pos, eSize()), clip, flags);
}

void gPainter::blit(gPixmap *pixmap, const eRect &pos, const eRect &clip, int flags)
{
	if (m_dc->islocked())
		return;
	gOpcode o;

	ASSERT(pixmap);

	o.opcode = gOpcode::blit;
	o.dc = m_dc.grabRef();
	pixmap->AddRef();
	o.parm.blit = new gOpcode::para::pblit;
	o.parm.blit->pixmap = pixmap;
	o.parm.blit->clip = clip;
	o.parm.blit->flags = flags;
	o.parm.blit->position = pos;
	submit(o);
}

void gPainter::drawRectangle(const eRect &area, bool useNew) {
	if ( m_dc->islocked() )
		return;
	gOpcode o;
	o.opcode=gOpcode::rectangle;
	o.dc = m_dc.grabRef();
	o.parm.rectangle = new gOpcode::para::prectangle;
	o.parm.rectangle->area = area;
	o.parm.rectangle->useNew = useNew;
	submit(o);
}

void gPainter::setPalette(gRGB *colors, int start, int len)
{
	if (m_dc->islocked())
		return;
	if (len <= 0)
		return;
	ASSERT(colors);
	gOpcode o;
	o.opcode = gOpcode::setPalette;
	o.dc = m_dc.grabRef();
	gPalette *p = new gPalette;

	o.parm.setPalette = new gOpcode::para::psetPalette;
	p->data = new gRGB[static_cast<size_t>(len)];

	memcpy(static_cast<void *>(p->data), colors, len * sizeof(gRGB));
	p->start = start;
	p->colors = len;
	o.parm.setPalette->palette = p;
	submit(o);
}

void gPainter::setPalette(gPixmap *source)
{
	ASSERT(source);
	setPalette(source->surface->clut.data, source->surface->clut.start, source->surface->clut.colors);
}

void gPainter::mergePalette(gPixmap *target)
{
	if (m_dc->islocked())
		return;
	ASSERT(target);
	gOpcode o;
	o.opcode = gOpcode::mergePalette;
	o.dc = m_dc.grabRef();
	target->AddRef();
	o.parm.mergePalette = new gOpcode::para::pmergePalette;
	o.parm.mergePalette->target = target;
	submit(o);
}

void gPainter::line(ePoint start, ePoint end)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::line;
	o.dc = m_dc.grabRef();
	o.parm.line = new gOpcode::para::pline;
	o.parm.line->start = start;
	o.parm.line->end = end;
	submit(o);
}

void gPainter::setOffset(ePoint val)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setOffset;
	o.dc = m_dc.grabRef();
	o.parm.setOffset = new gOpcode::para::psetOffset;
	o.parm.setOffset->rel = 0;
	o.parm.setOffset->value = val;
	submit(o);
}

void gPainter::moveOffset(ePoint rel)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setOffset;
	o.dc = m_dc.grabRef();
	o.parm.setOffset = new gOpcode::para::psetOffset;
	o.parm.setOffset->rel = 1;
	o.parm.setOffset->value = rel;
	submit(o);
}

void gPainter::resetOffset()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setOffset;
	o.dc = m_dc.grabRef();
	o.parm.setOffset = new gOpcode::para::psetOffset;
	o.parm.setOffset->rel = 0;
	o.parm.setOffset->value = ePoint(0, 0);
	submit(o);
}

void gPainter::resetClip(const gRegion &region)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setClip;
	o.dc = m_dc.grabRef();
	o.parm.clip = new gOpcode::para::psetClip;
	o.parm.clip->region = region;
	submit(o);
}

void gPainter::clip(const gRegion &region)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::addClip;
	o.dc = m_dc.grabRef();
	o.parm.clip = new gOpcode::para::psetClip;
	o.parm.clip->region = region;
	submit(o);
}

void gPainter::clippop()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::popClip;
	o.dc = m_dc.grabRef();
	submit(o);
}

void gPainter::waitVSync()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::waitVSync;
	o.dc = m_dc.grabRef();
	submit(o);
}

void gPainter::flip()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::flip;
	o.dc = m_dc.grabRef();
	submit(o);
}

void gPainter::notify()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::notify;
	o.dc = m_dc.grabRef();
	submit(o);
}

void gPainter::setCompositing(gCompositingData *comp)
{
	gOpcode o;
	o.opcode = gOpcode::setCompositing;
	o.dc = 0;
	o.parm.setCompositing = comp;
	comp->AddRef(); /* will be freed in ::thread */
	submit(o);
}

void gPainter::flush()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::flush;
	o.dc = m_dc.grabRef();
	submit(o);
}

void gPainter::end()
{
	if (m_dc->islocked())
		return;
}

void gPainter::sendShow(ePoint point, eSize size)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::sendShow;
	o.dc = m_dc.grabRef();
	o.parm.setShowHideInfo = new gOpcode::para::psetShowHideInfo;
	o.parm.setShowHideInfo->point = point;
	o.parm.setShowHideInfo->size = size;
	submit(o);
}

void gPainter::sendHide(ePoint point, eSize size)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::sendHide;
	o.dc = m_dc.grabRef();
	o.parm.setShowHideInfo = new gOpcode::para::psetShowHideInfo;
	o.parm.setShowHideInfo->point = point;
	o.parm.setShowHideInfo->size = size;
	submit(o);
}

void gPainter::sendListboxSelection(const gSelectionMotionSpec *spec)
{
	if (m_dc->islocked() || !m_dc->supportsListboxAnimations())
		return;
	gOpcode o;
	o.opcode = gOpcode::sendListboxSelection;
	o.dc = m_dc.grabRef();
	o.parm.setListboxSelection = spec ? new gSelectionMotionSpec(*spec) : nullptr;
	submit(o);
}
#ifdef USE_LIBVUGLES2
void gPainter::sendShowItem(long dir, ePoint point, eSize size)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::sendShowItem;
	o.dc = m_dc.grabRef();
	o.parm.setShowItemInfo = new gOpcode::para::psetShowItemInfo;
	o.parm.setShowItemInfo->dir = dir;
	o.parm.setShowItemInfo->point = point;
	o.parm.setShowItemInfo->size = size;
	submit(o);
}
void gPainter::setFlush(bool val)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setFlush;
	o.dc = m_dc.grabRef();
	o.parm.setFlush = new gOpcode::para::psetFlush;
	o.parm.setFlush->enable = val;
	submit(o);
}
void gPainter::setView(eSize size)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setView;
	o.dc = m_dc.grabRef();
	o.parm.setViewInfo = new gOpcode::para::psetViewInfo;
	o.parm.setViewInfo->size = size;
	submit(o);
}
#endif

gDC::gDC()
{
	m_spinner_pic = 0;
	m_border_width = 0;
	m_radius = 0;
	m_radius_edges = 0;
	m_gradient_orientation = 0;
	m_gradient_alphablend = false;
	m_gradient_fullSize = 0;
}

gDC::gDC(gPixmap *pixmap) : gDC()
{
	m_pixmap = pixmap;
}

gDC::~gDC()
{
	delete[] m_spinner_pic;
}

void gDC::discardOpcode(const gOpcode *o)
{
	switch (o->opcode)
	{
	case gOpcode::renderText:
		free(o->parm.renderText->text);
		delete o->parm.renderText;
		break;
	case gOpcode::renderPara:
		o->parm.renderPara->textpara->Release();
		delete o->parm.renderPara;
		break;
	case gOpcode::setFont:
		o->parm.setFont->font->Release();
		delete o->parm.setFont;
		break;
	case gOpcode::fill:
	case gOpcode::clear:
		delete o->parm.fill;
		break;
	case gOpcode::fillRegion:
		delete o->parm.fillRegion;
		break;
	case gOpcode::blit:
		o->parm.blit->pixmap->Release();
		delete o->parm.blit;
		break;
	case gOpcode::gradient:
	case gOpcode::setGradient:
		delete o->parm.gradient;
		break;
	case gOpcode::rectangle:
		delete o->parm.rectangle;
		break;
	case gOpcode::setPalette:
		delete[] o->parm.setPalette->palette->data;
		delete o->parm.setPalette->palette;
		delete o->parm.setPalette;
		break;
	case gOpcode::mergePalette:
		o->parm.mergePalette->target->Release();
		delete o->parm.mergePalette;
		break;
	case gOpcode::line:
		delete o->parm.line;
		break;
	case gOpcode::setBackgroundColor:
	case gOpcode::setForegroundColor:
		delete o->parm.setColor;
		break;
	case gOpcode::setBackgroundColorRGB:
	case gOpcode::setForegroundColorRGB:
		delete o->parm.setColorRGB;
		break;
	case gOpcode::setRadius:
		delete o->parm.radius;
		break;
	case gOpcode::setBorder:
		delete o->parm.border;
		break;
	case gOpcode::setOffset:
		delete o->parm.setOffset;
		break;
	case gOpcode::setClip:
	case gOpcode::addClip:
		delete o->parm.clip;
		break;
	case gOpcode::sendShow:
	case gOpcode::sendHide:
		delete o->parm.setShowHideInfo;
		break;
	case gOpcode::sendListboxSelection:
		delete o->parm.setListboxSelection;
		break;
#ifdef USE_LIBVUGLES2
	case gOpcode::sendShowItem:
		delete o->parm.setShowItemInfo;
		break;
	case gOpcode::setFlush:
		delete o->parm.setFlush;
		break;
	case gOpcode::setView:
		delete o->parm.setViewInfo;
		break;
#endif
	case gOpcode::popClip:
	case gOpcode::flush:
	case gOpcode::waitVSync:
	case gOpcode::flip:
	case gOpcode::enableSpinner:
	case gOpcode::disableSpinner:
	case gOpcode::incrementSpinner:
		break;
	default:
		eFatal("[gDC] cannot discard unexpected opcode %d", o->opcode);
	}
}

// Start of the UTF-8 character at pos, so a cut never splits a character.
static size_t utf8CharStart(const std::string &str, size_t pos)
{
	while (pos > 0 && (str[pos] & 0xC0) == 0x80)
		pos--;
	return pos;
}

static int measureTextWidth(const std::string &str, const gFont *textFont, const eRect &area)
{
	eTextPara para(area);
	para.setFont(textFont);
	para.renderString(str.c_str(), 0);
	return para.getBoundBox().width();
}

// Shorten the text until it fits into the area with the ellipsis.
static std::string shortenWithEllipsis(const std::string &text, const gFont *textFont, const eRect &area)
{
	const char *ellipsis = reinterpret_cast<const char *>(u8"…");
	int w = area.width();
	int bw = measureTextWidth(text, textFont, area);
	if (bw <= w)
		return text;
	size_t len = utf8CharStart(text, text.size() * w / bw); // Estimate, then shorten one character at a time.
	std::string shortened = text.substr(0, len) + ellipsis;
	while (len > 0 && measureTextWidth(shortened, textFont, area) > w)
	{
		len = utf8CharStart(text, len - 1);
		shortened = text.substr(0, len) + ellipsis;
	}
	return shortened;
}

void gDC::exec(const gOpcode *o)
{
	switch (o->opcode)
	{
	case gOpcode::setBackgroundColor:
		m_background_color = o->parm.setColor->color;
		m_background_color_rgb = getRGB(m_background_color);
		delete o->parm.setColor;
		break;
	case gOpcode::setForegroundColor:
		m_foreground_color = o->parm.setColor->color;
		m_foreground_color_rgb = getRGB(m_foreground_color);
		delete o->parm.setColor;
		break;
	case gOpcode::setBackgroundColorRGB:
		if (m_pixmap->needClut())
			m_background_color = m_pixmap->surface->clut.findColor(o->parm.setColorRGB->color);
		m_background_color_rgb = o->parm.setColorRGB->color;
		delete o->parm.setColorRGB;
		break;
	case gOpcode::setForegroundColorRGB:
		if (m_pixmap->needClut())
			m_foreground_color = m_pixmap->surface->clut.findColor(o->parm.setColorRGB->color);
		m_foreground_color_rgb = o->parm.setColorRGB->color;
		delete o->parm.setColorRGB;
		break;
	case gOpcode::setFont:
		m_current_font = o->parm.setFont->font;
		o->parm.setFont->font->Release();
		delete o->parm.setFont;
		break;
	case gOpcode::setGradient:
		m_gradient_colors = o->parm.gradient->colors;
		m_gradient_orientation = o->parm.gradient->orientation;
		m_gradient_alphablend = o->parm.gradient->alphablend;
		m_gradient_fullSize = o->parm.gradient->fullSize;
		delete o->parm.gradient;
		break;
	case gOpcode::setRadius:
		m_radius = o->parm.radius->radius;
		m_radius_edges = o->parm.radius->edges;
		delete o->parm.radius;
		break;
	case gOpcode::setBorder:
		m_border_color = o->parm.border->color;
		m_border_width = o->parm.border->width;
		delete o->parm.border;
		break;
	case gOpcode::renderText:
	{
		ePtr<eTextPara> para = new eTextPara(o->parm.renderText->area);
		int flags = o->parm.renderText->flags;
		int border = o->parm.renderText->border;
		int markedpos = o->parm.renderText->markedpos;
		int scrollpos = o->parm.renderText->scrollpos;
		if (markedpos != -1)
			border = 0;
		ASSERT(m_current_font);
		para->setFont(m_current_font, o->parm.renderText->tabwidth);

		if (flags & gPainter::RT_ELLIPSIS)
		{
			if (flags & gPainter::RT_WRAP) // Remove wrap
				flags -= gPainter::RT_WRAP;
			std::string text = o->parm.renderText->text;
			std::string shortened = shortenWithEllipsis(text, m_current_font, o->parm.renderText->area);
			if (shortened != text)
			{
				free(o->parm.renderText->text);
				o->parm.renderText->text = strdup(shortened.c_str());
			}
		}
		para->renderString(o->parm.renderText->text, (flags & gPainter::RT_WRAP) ? RS_WRAP : 0, border, markedpos);

		if (o->parm.renderText->text)
			free(o->parm.renderText->text);
		if (o->parm.renderText->offset)
			para->setTextOffset(*o->parm.renderText->offset);
		if (flags & gPainter::RT_HALIGN_LEFT)
			para->realign(eTextPara::dirLeft, markedpos, scrollpos);
		else if (flags & gPainter::RT_HALIGN_RIGHT)
			para->realign(eTextPara::dirRight, markedpos, scrollpos);
		else if (flags & gPainter::RT_HALIGN_CENTER)
			para->realign((flags & gPainter::RT_WRAP) ? eTextPara::dirCenter : eTextPara::dirCenterIfFits, markedpos, scrollpos);
		else if (flags & gPainter::RT_HALIGN_BLOCK)
			para->realign(eTextPara::dirBlock, markedpos, scrollpos);
		else
			para->realign(eTextPara::dirBidi, markedpos, scrollpos);
		if (o->parm.renderText->offset)
			*o->parm.renderText->offset = para->getTextOffset();

		ePoint offset = m_current_offset;

		if (o->parm.renderText->flags & gPainter::RT_VALIGN_CENTER)
		{
			eRect bbox = para->getBoundBox();
			int vcentered_top = o->parm.renderText->area.top() + ((o->parm.renderText->area.height() - bbox.height()) / 2);
			int correction = vcentered_top - bbox.top();
			// Only center if it fits, don't push text out the top
			if ((correction > 0) || (para->getLineCount() == 1))
			{
				offset += ePoint(0, correction);
			}
		}
		else if (o->parm.renderText->flags & gPainter::RT_VALIGN_BOTTOM)
		{
			eRect bbox = para->getBoundBox();
			int correction = o->parm.renderText->area.height() - bbox.height() - 2;
			offset += ePoint(0, correction);
		}
		if (markedpos != -1 || flags & gPainter::RT_UNDERLINE)
		{
			int glyphs = para->size();
			int left = 0, width = 0;
			int top = o->parm.renderText->area.top();
			int height = fontRenderClass::getInstance()->getLineHeight(*m_current_font);
			eRect bbox;
			std::vector<eRect> selection;
			if (markedpos == -2)
			{
				if (glyphs > 0)
				{
					// FIXME: Mark each line of text, not the whole rectangle.
					// (Currently no multiline text is all marked.)
					bbox = para->getBoundBox();
					left = bbox.left();
					width = bbox.width();
					if (height < bbox.height())
						height = bbox.height();
				}
			}
			else if (markedpos >= 0)
			{
				int length = markedpos > 0xFFFF ? markedpos >> 16 : 1;
				int position = markedpos & 0xFFFF;
				selection = para->getSelectionBoxes(position, length);
			}
			else if(flags & gPainter::RT_UNDERLINE)
			{
				if (glyphs > 0)
				{
					bbox = para->getBoundBox();
					left = bbox.left();
					width = bbox.width();
					top = height - 1;
					height = 1;
				}
			}

			if (width)
				selection.push_back(eRect(left, top, width, height));
			for (const auto &selected : selection)
			{
				int rowTop = top;
				while (height > 0 && rowTop + height <= selected.top())
					rowTop += height;
				bbox = eRect(selected.left(), rowTop, selected.width(), height);
				bbox.moveBy(offset);
				eRect area = o->parm.renderText->area;
				area.moveBy(offset);
				gRegion clip = m_current_clip & bbox & area;
				fillTextBackground(clip);
			}
		}

		para->setBlend(flags & gPainter::RT_BLEND);

		if (border)
		{
			para->blit(*this, offset, m_background_color_rgb, o->parm.renderText->bordercolor, true);
			para->blit(*this, offset, o->parm.renderText->bordercolor, m_foreground_color_rgb);
		}
		else
		{
			para->blit(*this, offset, m_background_color_rgb, m_foreground_color_rgb, false, markedpos != -1);
		}
		delete o->parm.renderText;
		break;
	}
	case gOpcode::renderPara:
	{
		o->parm.renderPara->textpara->blit(*this, o->parm.renderPara->offset + m_current_offset, m_background_color_rgb, m_foreground_color_rgb);
		o->parm.renderPara->textpara->Release();
		delete o->parm.renderPara;
		break;
	}
	case gOpcode::fill:
	{
		eRect area = o->parm.fill->area;
		area.moveBy(m_current_offset);
		gRegion clip = m_current_clip & area;
		if (m_pixmap->needClut())
			m_pixmap->fill(clip, m_foreground_color);
		else
			m_pixmap->fill(clip, m_foreground_color_rgb);
		delete o->parm.fill;
		break;
	}
	case gOpcode::fillRegion:
	{
		o->parm.fillRegion->region.moveBy(m_current_offset);
		gRegion clip = m_current_clip & o->parm.fillRegion->region;
		if (m_pixmap->needClut())
			m_pixmap->fill(clip, m_foreground_color);
		else
			m_pixmap->fill(clip, m_foreground_color_rgb);
		delete o->parm.fillRegion;
		break;
	}
	case gOpcode::clear:
		if (m_pixmap->needClut())
			m_pixmap->fill(m_current_clip, m_background_color);
		else
			m_pixmap->fill(m_current_clip, m_background_color_rgb);
		delete o->parm.fill;
		break;
	case gOpcode::blit:
	{
#ifdef GFX_DEBUG_DRAWRECT
		Stopwatch s;
#endif
		gRegion clip;
		// this code should be checked again but i'm too tired now

		o->parm.blit->position.moveBy(m_current_offset);

		if (o->parm.blit->clip.valid())
		{
			o->parm.blit->clip.moveBy(m_current_offset);
			clip.intersect(gRegion(o->parm.blit->clip), m_current_clip);
		}
		else
			clip = m_current_clip;
		if (!o->parm.blit->pixmap->surface->transparent)
			o->parm.blit->flags &=~(gPixmap::blitAlphaTest|gPixmap::blitAlphaBlend);
		m_pixmap->blit(*o->parm.blit->pixmap, o->parm.blit->position, clip, m_radius, m_radius_edges, o->parm.blit->flags);
#ifdef GFX_DEBUG_DRAWRECT
		if(m_radius)
		{
			s.stop();
			FILE *handle = fopen("/tmp/drawRectangle.perf", "a");
			if (handle) {
				fprintf(handle, "%dx%dx%d|%u\n", o->parm.blit->pixmap->size().width(), o->parm.blit->pixmap->size().height(),o->parm.blit->pixmap->surface->bpp, s.elapsed_us());
				fclose(handle);
			}
		}
#endif
		m_radius = 0;
		m_radius_edges = 0;
		o->parm.blit->pixmap->Release();
		delete o->parm.blit;
		break;
	}
	case gOpcode::rectangle:
	{
#ifdef GFX_DEBUG_DRAWRECT
		Stopwatch s;
#endif
		o->parm.rectangle->area.moveBy(m_current_offset);
		gRegion clip = m_current_clip & o->parm.rectangle->area;
		m_pixmap->drawRectangle(clip, o->parm.rectangle->area, m_background_color_rgb, m_border_color, m_border_width, m_gradient_colors, m_gradient_orientation, m_radius, m_radius_edges, m_gradient_alphablend, m_gradient_fullSize, o->parm.rectangle->useNew);
		m_border_width = 0;
		m_radius = 0;
		m_radius_edges = 0;
		m_gradient_orientation = 0;
		m_gradient_fullSize = 0;
		m_gradient_alphablend = false;
		m_gradient_colors.clear();
#ifdef GFX_DEBUG_DRAWRECT
		s.stop();
		FILE *handle = fopen("/tmp/drawRectangle.perf", "a");
		if (handle) {
			eRect area = o->parm.rectangle->area;
			fprintf(handle, "%dx%dx%dx%d|%u\n", area.left(), area.top(), area.width(), area.height(), s.elapsed_us());
			fclose(handle);
		}
#endif
		delete o->parm.rectangle;
		break;
	}
	case gOpcode::setPalette:
		if (o->parm.setPalette->palette->start > m_pixmap->surface->clut.colors)
			o->parm.setPalette->palette->start = m_pixmap->surface->clut.colors;
		if (o->parm.setPalette->palette->colors > (m_pixmap->surface->clut.colors - o->parm.setPalette->palette->start))
			o->parm.setPalette->palette->colors = m_pixmap->surface->clut.colors - o->parm.setPalette->palette->start;
		if (o->parm.setPalette->palette->colors)
			memcpy(static_cast<void *>(m_pixmap->surface->clut.data + o->parm.setPalette->palette->start), o->parm.setPalette->palette->data, o->parm.setPalette->palette->colors * sizeof(gRGB));

		delete[] o->parm.setPalette->palette->data;
		delete o->parm.setPalette->palette;
		delete o->parm.setPalette;
		break;
	case gOpcode::mergePalette:
		m_pixmap->mergePalette(*o->parm.mergePalette->target);
		o->parm.mergePalette->target->Release();
		delete o->parm.mergePalette;
		break;
	case gOpcode::line:
	{
		ePoint start = o->parm.line->start + m_current_offset, end = o->parm.line->end + m_current_offset;
		if (m_pixmap->needClut())
			m_pixmap->line(m_current_clip, start, end, m_foreground_color);
		else
			m_pixmap->line(m_current_clip, start, end, m_foreground_color_rgb);
		delete o->parm.line;
		break;
	}
	case gOpcode::addClip:
		m_clip_stack.push(m_current_clip);
		o->parm.clip->region.moveBy(m_current_offset);
		m_current_clip &= o->parm.clip->region;
		delete o->parm.clip;
		break;
	case gOpcode::setClip:
		o->parm.clip->region.moveBy(m_current_offset);
		m_current_clip.intersect(o->parm.clip->region, eRect(ePoint(0, 0), m_pixmap->size()));
		delete o->parm.clip;
		break;
	case gOpcode::popClip:
		if (!m_clip_stack.empty())
		{
			m_current_clip = m_clip_stack.top();
			m_clip_stack.pop();
		}
		break;
	case gOpcode::setOffset:
		if (o->parm.setOffset->rel)
			m_current_offset += o->parm.setOffset->value;
		else
			m_current_offset = o->parm.setOffset->value;
		delete o->parm.setOffset;
		break;
	case gOpcode::waitVSync:
		break;
	case gOpcode::flip:
		break;
	case gOpcode::flush:
		break;
	case gOpcode::sendShow:
		break;
	case gOpcode::sendHide:
		break;
	case gOpcode::sendListboxSelection:
		break;
#ifdef USE_LIBVUGLES2
	case gOpcode::sendShowItem:
		break;
	case gOpcode::setFlush:
		break;
	case gOpcode::setView:
		break;
#endif
	case gOpcode::enableSpinner:
		enableSpinner();
		break;
	case gOpcode::disableSpinner:
		disableSpinner();
		break;
	case gOpcode::incrementSpinner:
		incrementSpinner();
		break;
	default:
		eFatal("[gRC] gDC Error: Illegal opcode %d, expect memory leak!", o->opcode);
	}
}

void gDC::fillTextBackground(const gRegion &clip)
{
	if (m_pixmap->needClut())
		m_pixmap->fill(clip, m_foreground_color);
	else
		m_pixmap->fill(clip, m_foreground_color_rgb);
}

void gDC::renderGlyph(const ePoint &pos, gPixmap *glyph_mask, const gRGB &color, const gRegion *textClip)
{
	eFatal("[gDC] Hardware renderer does not implement glyph rendering");
}

gRGB gDC::getRGB(gColor col)
{
	if ((!m_pixmap) || (!m_pixmap->surface->clut.data))
		return gRGB(col, col, col);
	if (col < 0)
	{
		eFatal("[gRC] gDC Error: getRGB transp!");
		return gRGB(0, 0, 0, 0xFF);
	}
	return m_pixmap->surface->clut.data[col];
}

void gDC::enableSpinner()
{
	ASSERT(m_spinner_saved);

	/* save the background to restore it later. We need to negative position because we want to blit from the middle of the screen. */
	m_spinner_saved->blit(*m_pixmap, eRect(-m_spinner_pos.topLeft(), eSize()), gRegion(eRect(ePoint(0, 0), m_spinner_saved->size())), 0, 0 ,0);

	incrementSpinner();
}

void gDC::disableSpinner()
{
	ASSERT(m_spinner_saved);

	/* restore background */
	m_pixmap->blit(*m_spinner_saved, eRect(m_spinner_pos.topLeft(), eSize()), gRegion(m_spinner_pos), 0, 0, 0);
}

void gDC::incrementSpinner()
{
	ASSERT(m_spinner_saved);

#if 0
	int i;
	static int blub;
	blub++;

	for (i = 0; i < 5; ++i)
	{
		int x = i * 20 + m_spinner_pos.left();
		int y = m_spinner_pos.top();

		int col = ((blub - i) * 30) % 256;

		m_pixmap->fill(eRect(x, y, 10, 10), gRGB(col, col, col));
	}
#endif

	m_spinner_temp->blit(*m_spinner_saved, eRect(0, 0, 0, 0), eRect(ePoint(0, 0), m_spinner_pos.size()), 0, 0, 0);

	if (m_spinner_pic[m_spinner_i])
		m_spinner_temp->blit(*m_spinner_pic[m_spinner_i], eRect(0, 0, 0, 0), eRect(ePoint(0, 0), m_spinner_pos.size()), 0, 0, gPixmap::blitAlphaBlend);

	m_pixmap->blit(*m_spinner_temp, eRect(m_spinner_pos.topLeft(), eSize()), gRegion(m_spinner_pos), 0, 0, 0);
	m_spinner_i++;
	m_spinner_i %= m_spinner_num;
}

void gDC::setSpinner(eRect pos, ePtr<gPixmap> *pic, int len)
{
	ASSERT(m_pixmap);
	ASSERT(m_pixmap->surface);
	m_spinner_saved = new gPixmap(pos.size(), m_pixmap->surface->bpp);
	m_spinner_temp = new gPixmap(pos.size(), m_pixmap->surface->bpp);
	m_spinner_pos = pos;

	m_spinner_i = 0;
	m_spinner_num = len;

	int i;
	if (m_spinner_pic)
		delete[] m_spinner_pic;

	m_spinner_pic = new ePtr<gPixmap>[len];

	for (i = 0; i < len; ++i)
		m_spinner_pic[i] = pic[i];
}

DEFINE_REF(gDC);

eAutoInitPtr<gRC> init_grc(eAutoInitNumbers::graphic, "gRC");
