## Enigma2 ##
[![License: GPL v2](https://img.shields.io/badge/License-GPL%20v2-blue.svg)](https://www.gnu.org/licenses/old-licenses/gpl-2.0.en.html)
## To build Enigma2:
 https://wiki.openpli.org/Information_for_Developers

## Experimental GLES shaders

`E2EGL_DIRECT=1` selects an experimental Vu+ EGL session without the trial
supervisor or its approval timeout when experimental main EGL is compiled.
It preserves normal launcher exit codes after attempting render-thread and
NXPL cleanup; returned cleanup calls do not prove physical display release.
The normal framebuffer remains the default. Teletext suspension and restart
are attempted without supervisor approval, but receiver behavior is unverified.
Detected fatal graphics failures still terminate the process with status 125.
When explicitly enabled with `E2EGL_GPU_FILL=1`, solid fills and clears use
GLES and immediately read back changed pixels into the CPU pixmap. Other
drawing and the final full-surface presentation remain CPU-based. Readback may
be slow; a failed GLES fill is logged and disables this path in favor of CPU
drawing. The user reports that direct mode boots, restarts and exits teletext
successfully on the receiver.
In direct mode, showing or hiding a window cross-fades the whole screen from
the previous frame to the new one for about 200 ms. Set `E2EGL_WINDOW_FADE=0`
to disable it. It needs none of the options below. The previous frame is
uploaded only when a window changes and is released after the fade; other
presentations are unchanged. The fade ends with the exact new frame. It blocks
the render thread while it runs. If it fails, it is logged once and disabled,
and presentation continues without it. Dialogs that turn animation off, such as
volume and picture-in-picture, do not fade. The normal framebuffer does not use
this path. The fade has not been validated on the receiver.
`E2EGL_TEXTURE_SCENE=1` additionally enables an experimental main-DC path for
unscaled 32-bit and indexed 8-bit software pixmaps, including alignment, an
explicit blit clip and alpha test. Scale flags are also accepted when the size
is unchanged.
For sources marked opaque, alpha flags are ignored as in software.
Alpha blending remains on the CPU by default. With the additional experimental
`E2EGL_EXACT_BLEND=1` opt-in in direct mode, unscaled 32-bit and indexed 8-bit alpha-blended blits can use a
high-precision GLES shader and a snapshot of the destination. Unsupported
precision and actual scaling stay on the CPU. The user observed crashes with
this option enabled, but their cause is unconfirmed; copying the scene may also be expensive.
This option does not prove a speedup and is not needed for the window fade.
With either blending option, a blended blit only joins a GLES batch that an
opaque or alpha-tested blit has already started; otherwise the CPU draws it.
Each new batch uploads the whole surface and is read back before the next CPU
operation, so letting blended blits start batches multiplied those transfers.
This reduces them by construction; the effect on the receiver has not been measured.
Alternatively, `E2EGL_STANDARD_BLEND=1` enables experimental standard GLES
alpha blending for eligible unscaled blits, similar to openATV. It avoids the
per-blit destination snapshot but can differ from software blending by pixel
values. Small 32-bit source textures for standard-blend and non-blended scene
blits use a bounded, content-checked cache to
avoid repeated uploads. It is off by default and cannot be combined with `E2EGL_EXACT_BLEND=1`.
It still requires `E2EGL_TEXTURE_SCENE=1` and has not been validated on the
receiver. Neither option changes the framebuffer renderer.
Texture blits are drawn to a retained GLES scene, with changed regions synchronized
to CPU before software drawing, a render-thread callback, presentation,
resize or shutdown. Nearby dirty rectangles can share one readback when the
extra area is at most 25% of the dirty bytes and 1 MiB; only dirty pixels are
copied into the CPU surface. State-only commands can run between texture blits without
ending the batch. Window notifications also leave the
batch pending. Other blits and drawing continue on the CPU. The scene
starts each batch from the CPU surface, except when an unblended, unmasked
full-screen blit overwrites an existing scene; it is not yet a full GPU renderer
and may not improve performance. When its dimensions are unchanged, the scene
texture and framebuffer are reused for the next full CPU upload. This option is disabled by default. Direct
access to pixmap memory is not intercepted; callers must serialize CPU access
with the render thread. Compatibility with all external plugins is unverified.
If pending GPU pixels cannot be synchronized before a render callback, Enigma2
terminates rather than allowing that callback to use an outdated CPU pixmap.
Renderer and presenter C++ tests and an extracted DC dispatch test passed on a
local ANGLE GLES2 context with host-side surface and render-thread fixtures.
They do not replace the full Linux/X11 or receiver tests.

On the Vu+ Duo 4K SE, the user reports that the image identifying itself as
revision `f6a5da1` boots and its menus display correctly. Its Enigma2 process
had `E2EGL_TEXTURE_SCENE=1`, and its debug log recorded GLES fills with CPU
readback. The log did not contain the successful texture-blit message, so
texture usage on the receiver remains unconfirmed. The installed ZIP's
checksum was not independently checked. No performance comparison was made.

OpenViX EGL comparison: [analysis in Spanish](doc/OPENVIX_EGL_ANALISIS.md).

On a Vu+ Duo 4K SE running the public openATV 8.1.0 beta image dated
2026-12-19, the receiver information screen reported the Vuplus e2egl/GLES
backend, EGL 1.4, GLES 2.0 and destroyed swap behavior. It reported a
1280x720 logical resolution and a 1920x1080 surface. The running Enigma2
process mapped `libnxpl.so` and `libv3ddriver.so`. These observations apply
to that image, not to this experimental renderer.
The experimental presenter draws the entire supplied surface before each swap
and does not rely on preserved buffer contents. The existing software-rendered
tests do not establish its behavior on the Vu+ driver, or prove physical display
release or recovery. OpenATV also clears the legacy framebuffer during native
window setup; that operation has not been validated for this project and must
not be copied into its startup path without resolving display ownership.

The isolated Qt EGLFS build produced an ARM
`libqeglfs-libvupl-integration.so` in CI; this is a build result, not a device
test or an Enigma2 EGL backend.

The optional `--enable-gles-shaders` configure flag builds GLES text, basic
drawing and texture shaders. It does not select EGL output: the framebuffer
remains active. The build checks for EGL and GLES2 headers and
libraries, including systems without `egl.pc` or `glesv2.pc`. The shader test
uses software Mesa; Vu+ libraries and hardware behavior still need separate
cross-build and device validation. The optional code can upload a snapshot of
an 8-, 16- or 32-bit surface as a texture; it does not track later changes.
An experimental cache reuses matching 8-bit snapshots and checks pixels and
palette contents on every lookup. An off-screen renderer uses that cache and
uploads other surface formats separately. It requires a caller-owned GLES2
context; it is not the main Enigma2 renderer. The cache's 16 MiB budget
estimates snapshot and texture pixel storage; driver overhead is not included.
The experimental retained GPU scene supports region-based CPU uploads and
readbacks, and an unscaled, clipped 32-bit overwrite blit directly into the
scene. Eligible blits are connected to the optional main DC as described
above; their execution on the receiver remains unconfirmed. It does not
automatically track surface changes. The optional main DC fill path reads
changed pixels back immediately.
The experimental font path also skips glyph dispatch when the paragraph clip
is empty, following openATV's text clipping optimization. Font atlas identity
and cache-lifetime changes are not integrated.
An experimental presenter creates a GLES2 pbuffer or accepts a native window
provider on the render thread. Optional `--enable-egl-native-tests` builds
X11 window tests, run with Xvfb in CI. `--enable-vuplus-egl-provider` also
requires `--enable-gles-shaders` and builds an experimental Vu+ NXPL provider;
it does not activate EGL output. It links through `nxpl.pc` or directly against
`libnxpl`, `libdvb_client` and `libdvb_base`, followed by EGL to resolve NXPL's
driver dependencies; `NXPL_CFLAGS` and `NXPL_LIBS`
can be supplied for other SDK layouts. CI uses mock libraries only: the NXPL
declarations, linking and lifecycle still require target SDK and hardware
validation. The provider must outlive the presenter and its successful stop;
keep it alive across restarts because Nexus registration is retained by default.
An independent `--enable-vupl-egl-provider` builds an experimental alternative
using Vu+'s `eglvuplus.h` and `libvupl.pc`; it also requires
`--enable-gles-shaders` and does not select EGL output. On Vu+ Duo 4K SE,
linking requires `libnxpl` and `libEGL` as well. If the pkg-config metadata is
missing or incomplete, configure checks the header and libraries directly.
`VUPL_CFLAGS` and `VUPL_LIBS`
may be set for other layouts; an override must include all required libraries.
CI uses a mock API, not the vendor SDK. The provider keeps platform and display
registration alive after suspension and does not confirm framebuffer release;
it must outlive the presenter and be kept alive across restarts. It refuses to
retry an uncertain platform, registration or window creation failure, or change
the initialized dimensions. On the examined Duo 4K SE library, window creation
consults client composition internally before returning; the mock failure test
cannot establish the real failure path's safety. Initialization, visibility,
cleanup and resize have not been validated on the receiver; do not use it as a
production display path.
The Vu+ cube example (`libvupl-example-cube-0.2.1.r1.tar.gz`, SHA-256
`eeda739794d85a79e0beaafd836136367ff50d85a7adf8bba5b40874c3377c9f`) is
available from
https://source.mynonpublic.com/vuplus/release/support/libvupl-example-cube-0.2.1.r1.tar.gz.
It initializes the platform, registers it and creates a window without calling
`VUGLES_SetVisible`; it also sets the window position. Its shutdown closes EGL,
destroys the window, unregisters the platform and terminates it. This example
does not establish that the screen is released for framebuffer use, or that its
shutdown sequence is safe for Enigma2 and other display users.
`E2EGL_VUPLUS_RELEASE_NXPL` and `E2EGL_VUPLUS_UNINIT_NEXUS` opt in to
experimental shutdown cleanup and should not be enabled without device
validation. An additional, default-off `E2EGL_VUPLUS_ORDERLY_STOP=1` trial
attempts shutdown on the render thread only after the supervised main loop
returns. It first stops EGL and the native window; only if unregister remains
blocked does it attempt the two explicitly enabled NXPL cleanup calls. The
main thread waits at most two seconds before terminating; a queued but unstarted
request is cancelled. Errors, forced exits and hung driver calls remain
unconfirmed, and the persistent guard is not cleared. Returning from the NXPL
calls is not evidence that the hardware is available to framebuffer. This
change has not yet been compiled or tested on the receiver.
This does not replace the main device context or provide an
automatic framebuffer fallback. An isolated handover presenter can close EGL and send
the current surface to a caller-supplied fallback only if the provider confirms
display ownership has been released. The Vu+ provider does not yet confirm this,
so its framebuffer fallback remains blocked. Failed cleanup or fallback
presentation requires an explicit retry on the owning thread. X11 tests use a
simulated destination and exercise failed suspension, retry and redraw after
restart; they do not prove framebuffer or teletext handover on Vu+ hardware.
The tests also simulate a busy framebuffer and an external user releasing it
before EGL restarts; they do not call `fbClass::lock()` or prove thread safety.
An experimental `gEGLDC` uses a stable, software-owned 32-bit pixmap for CPU
drawing and presents on flush through that handover. It is not selected as the
main DC during normal startup and does not implement GPU-accelerated drawing.
An explicit render-thread operation registers it as `gMainDC` only after EGL
starts, and refuses an existing main DC. Backend selection
must be serialized before exposing the DC to other threads. Explicit unregister
requires successful stop and provider confirmation that the native display was
released; submissions and main-DC users must be serialized by the caller.
Registration retains the DC until explicit unregister, including if release
is uncertain. The provider must remain alive until unregister and is queried
again on retry; surface storage and callbacks still require caller-managed
lifetimes. This mechanism does not prove that the Vu+ display is released.
X11 exercises this with a simulated successor, not a physical framebuffer.
An X11 test-only startup selector models choosing the simulated framebuffer or
EGL before publishing the main DC. It checks an existing-DC conflict before
opening an EGL window, draws through a selected EGL DC, and rejects a failed
startup with uncertain cleanup without constructing a framebuffer successor.
It also checks that selecting EGL does not report readiness before the first
successful frame, that a later presentation failure revokes readiness before
the failure notification, and that failure on the first frame reports no
readiness. Both presentation failures suspend drawing without fallback.
Another X11 fixture connects this simulated selection to the trial channel and
a simulated peer: it checks readiness, acknowledgment, revocation and fatal
event ordering, as well as a lost readiness channel requesting a stop. The
fixture explicitly performs the stop; requesting it does not stop rendering,
and this is not a test of the actual supervisor process or hardware release.
An additional X11 test mode runs the simulated selector under the actual
supervisor. It holds the first frame until the test verifies that approval is
unavailable, then exercises normal confirmation, failure before the first
frame and fatal failure after approval. This remains a test executable and
does not select the application's renderer or establish hardware recovery.
The model does not exercise `eInit`, the real framebuffer, teletext, or
concurrent consumers; it is not connected to application startup.
Real startup has an additional ordering constraint: `eMain` advances the
initialization runlevel before looking up `gMainDC` and constructing the
desktop. The framebuffer DC registers at `graphic-1`, while `gRC` starts at
`graphic`, so a render-thread EGL registration cannot simply run first.
The font renderer also starts at `graphic-1` and captures the current `fbClass`
pointer; its order relative to the framebuffer DC must not be assumed.
`eInit::setRunlevel` does not provide a startup-success result or automatic
rollback for a component reporting failure. On shutdown it visits runlevels in
descending order, but closes components within the same level in registration
order, not reverse order. The initializer's reference to `gRC` at `graphic` is
released before components at `graphic-1`; actual destruction also depends on
other references. A future EGL design cannot rely on its render thread still
being available when a lower-level component is closed. Components registered at
the same level also need explicit lifetime coordination rather than an assumption
about their relative startup or shutdown order.

An experimental, compile-time option, `--enable-experimental-main-egl`,
is off by default and requires the Vu+ NXPL provider and framebuffer build.
For a supervised trial with `E2EGL_GUARDED_SINGLE_PASS=1`, it selects an
unpublished framebuffer before graphics initialization and attempts to register
the EGL DC before later initialization. First presentation reports readiness;
selection alone does not. Failures request an emergency process exit, and a
normal trial exit also terminates with status 125 without normal cleanup.
The main entry now checks acknowledgement and approval on the render thread
and authorizes the existing teletext transition after approval. A user-reported
Vu+ image build completed with this integration; runtime behavior remains
unvalidated. The trial does not send heartbeats. Crash-screen and signal behavior remain unvalidated. Its
environment flag does not prove a persistent guard is present, and SysV
respawns and other graphics users remain unprotected. A Linux build with a
mock NXPL library and isolated X11 tests cover the selected, failed and
cleanup-pending helper paths; they do not exercise actual Vu+ NXPL or physical
hardware. Do not enable this experiment on a receiver.
In that Linux environment, the launcher suite and three grouped supervised
graphics tests also passed. A separate non-GLES build passed its simulated
framebuffer initialization, resize and glyph diagnostics. These tests did not
execute the new main entry or establish protection against external restarts.
The isolated `test_graphics_init` executable links the real `eInit` implementation
to mock components. It exercises both registration orders at `graphic-1`,
startup and shutdown across `graphic`, and continued initialization after a
component reports failure through its own state. It does not start the actual
render thread, choose a backend, or access graphics hardware.
A separate opt-in X11 test compiles the same `eInit` implementation under
test-only symbol names and uses its isolated registry to start and stop a real
`gRC`. While that thread is running it executes the existing native-window
tests, including the test-only EGL startup selector. A mock prerequisite stands
in for the `graphic-1` components. This does not exercise the application's
actual initializer registry, physical framebuffer, real teletext, or receiver
startup.
Other existing test components may still attempt to open `/dev/fb0`.
Teletext directly locks `fbClass`, and the crash screen also looks up
`gMainDC`. `gFBDC` constructs and owns the `fbClass` instance, but
`fbClass` does not clear its singleton pointer when destroyed. Consequently,
removing a framebuffer DC can leave `fbClass::getInstance()` pointing to a
destroyed object. Clearing that pointer alone would not make teletext safe:
its start and completion paths dereference the singleton without a null check,
and active users must be synchronized with any framebuffer teardown.
The host-only `test_fb_lock` diagnostic compiles the real `fbClass` against
simulated system calls. It checks normal locking and records that a failed
manual-blit disable can still return a descriptor, and that `unlock()` clears
its lock even when mode and palette restoration fail. In GLES builds, detected
manual-blit transition, mode-restoration, or palette-restoration failures during
lock/unlock disable the experimental EGL framebuffer fallback for the remaining
lifetime of that framebuffer instance. For a 32-bit mode, `FBIOPUTCMAP`
returning `EINVAL` still disables framebuffer fallback but permits a separate
EGL restart after teletext; other palette errors continue to block that restart.
This accommodates a reported Vu+ driver rejection and still requires receiver
verification. A failed variable-screen-info query or a
reported mode mismatch during `SetMode` also disables it. A failed
fixed-screen-info query now makes `SetMode` fail before using uninitialized
data. If that failure occurs while setting the `gFBDC` resolution or restoring
the framebuffer during unlock, Enigma2 logs the error and exits without
attempting a graphics-dependent crash screen. A service manager may restart
it. This applies with and without GLES; normal successful lock/unlock behavior
is unchanged. Other failures remain outside this check, and it does not confirm
exclusive ownership. Run the diagnostic in an
isolated environment with no physical framebuffer. These observations do not
test a receiver or establish an exclusive ownership protocol.
When the framebuffer device is unavailable, `lock()` fails without marking
the framebuffer as locked. This does not distinguish an occupied framebuffer
from other errors or establish display ownership.
In GLES builds, `unlockForEGL()` also reports detected framebuffer restoration
failures, including a failed blit during mode restoration. It returns false for
an absent lock or a previous operation unsafe for EGL restart; the rejected
32-bit palette case above does not prevent an EGL restart. A true result is not proof that
teletext or another process released the display; callers must serialize
framebuffer users and establish that separately. The experimental teletext
integration described below coordinates visual suspension, not exclusive
display handover.
The opt-in `test_gfbdc_no_gles` host diagnostic exercises initialization,
resizing, and the fixed-info failure path using the real `gFBDC` implementation
with a simulated framebuffer in a separate non-GLES build. It must also run
in an isolated environment without access to a physical framebuffer.
The experimental `gFBDC(false)` constructor retains framebuffer ownership
without registering a main DC; the existing default constructor still registers
it normally. It does not change automatic initialization or select EGL. A caller
must prevent concurrent framebuffer instances and retain the object while any
framebuffer user exists. Construction still initializes and modifies the
framebuffer, so coexistence with a receiver's EGL provider is not established.
With GLES enabled, `prepareEGLFramebufferAutoInit()` can explicitly select
an unpublished automatic framebuffer before graphics startup. The selection
is fixed for the process after automatic initialization begins, including any
subsequent reinitialization. The caller must serialize startup and prevent
other framebuffer instances. Default startup still rejects EGL trials; the
disabled-by-default main experiment calls this helper. Tests exercise the selection and runlevel
sequence with an isolated automatic-initializer shim and simulated framebuffer;
they do not exercise physical framebuffer initialization or display ownership.
`getEGLFramebufferAutoInitSize()` obtains the configured dimensions only while
that unpublished automatic framebuffer exists; it leaves the output unchanged
on failure. Its caller must serialize initialization, mode changes and teardown.
The dimensions do not confirm physical display ownership or a visible frame.
`gEGLDC::createSoftwareDC()` creates an unpublished EGL DC with a zeroed,
owned 32-bit CPU pixmap at a supplied size. It rejects invalid dimensions and
requires the graphics accelerator to outlive the DC and its pixmap; existing
pixmap allocation terminates the process on allocation failure. An isolated
X11 test uses the simulated retained framebuffer's dimensions and checks
startup, drawing and shutdown. The experimental main entry reaches this helper
through supervised selection; default startup does not.
Another isolated runlevel test starts an accelerator before the simulated
framebuffer and render thread, then creates the owned surface, draws through
EGL and retries a simulated pending cleanup before shutting down in reverse
runlevel order. It does not exercise the application's initializer registry or
prove physical display ownership or recovery.
The same isolated runlevel test also connects an owned surface and the retained
simulated framebuffer to a simulated trial peer. It checks first-frame
readiness, acknowledgement, approval, rejected resolution and presentation
failures, fatal notification and explicit shutdown after a simulated cleanup failure. This
does not run the real supervisor or connect the application's startup.
`gEGLDC::createSupervisedSoftwareDC()` prepares the same owned surface with
trial readiness and fatal notifications configured, without starting EGL or
publishing a main DC. Its output must be empty, and failure leaves it unchanged.
The initialized channel, stop signal and notifier must outlive the DC and its
callbacks; accelerator and provider lifetime requirements remain unchanged.
The experimental main entry uses this helper through framebuffer selection.
`createEGLFramebufferTrialDC()` obtains the retained automatic framebuffer's
current dimensions and uses them to prepare an unpublished supervised DC. It
does not start EGL or select the main DC; callers must serialize framebuffer
mode changes and teardown, and preserve the same resource lifetimes. The
isolated test covers an unavailable framebuffer, simulated size changes,
startup and shutdown. The experimental main entry uses it through selection.
`startEGLFramebufferTrial()` prepares that candidate and attempts EGL
selection, reporting preparation and startup states separately. Once prepared,
the output retains the candidate even on failure, including pending cleanup.
The caller must establish safe display ownership beforehand and must not use a
framebuffer fallback merely because startup failed or cleanup stopped. This
helper is called by the disabled-by-default experimental main entry.
For a startup `cleanupPending` result the candidate was not registered;
retry `stop()` on the render thread, rather than `stopAsMain()`.
The isolated X11 tests cover successful selection, an existing main-DC
conflict, preparation failure, and startup failure with both stopped and
pending cleanup; they do not prove receiver display release.
An additional opt-in test runs that selection under the actual supervisor with
isolated graphics initialization, a simulated retained framebuffer and an X11
window. It covers approval and failures before and after the first frame; it
does not run Enigma2's startup or establish receiver recovery.
The launcher functions are also exercised with that selection and a simulated
framebuffer successor, including pending cleanup and pending unregistration
retried after approval once the test provider confirms simulated release.
These process-level checks do not prove physical display release or safe
fallback on a receiver.
The launcher test also simulates pending cleanup before registration. A
confirmation timeout can stop the child and start the simulated framebuffer
successor while cleanup is still pending; this does not establish a safe
recovery path for a physical display.
An additional isolated test wraps the same timed-out graphics scenario with the
experimental guard and the launcher's real single-pass loop gate. It checks
that a simulated internal restart and a later guarded restart are blocked while
the guard remains armed. This does not guard other entry points or prove that
display users have stopped or that hardware ownership has been released.
The same test setup covers confirmed selection, a presentation failure and
normal shutdown with simulated pending cleanup or unregistration. Even after
successful simulated shutdown, the guard remains armed and blocks a later
guarded start; no automatic recovery is implemented.
Another isolated run uses the experimental startup's actual boot-policy check
and guard wrapper with the supervised graphics test. It covers normal shutdown,
post-approval presentation failure and startup-cleanup timeout. It does not run
S70, SysV startup or the application's real graphics initialization.
The experimental `gEGLDC::startAsMain` performs serialized EGL startup and
main-DC registration on the render thread without presenting a framebuffer
fallback. Its caller must first establish safe display ownership. A successful
registration is not a displayed frame. A stopped
startup failure does not prove display release; pending cleanup must retain
the provider and surface. The disabled-by-default experimental main entry calls
this helper.
`stopAsMain` pairs it with serialized shutdown and unregisters only after the
provider confirms release. Cleanup or unregistration can remain pending and
must not trigger framebuffer use. Callers must stop submissions and serialize
all main-DC users first; this does not prove receiver display ownership.
The opt-in X11 tests compile the real `gFBDC` implementation with a simulated
framebuffer and check both registration modes while a test EGL DC is registered
and stopped. They do not prove physical device sharing or exclusive release.
An isolated initializer test also constructs the non-published `gFBDC` with
that simulated device at `graphic-1`, starts a real `gRC` at `graphic`, and
registers and stops an X11 EGL DC before stopping `gRC` and the framebuffer.
While that framebuffer is retained, an X11 test exercises the real teletext
wrapper with a simulated LCD and framebuffer adapter. The wrapper suspends and
restarts the selected EGL DC around the simulated lock; shutdown uses
`stopAsMain` and waits for simulated release confirmation. The simulated lock
does not perform device I/O or establish physical ownership.
This tests an explicit test-only lifecycle, not application startup, real font
initialization, real teletext, or a receiver's native provider.
The experimental wrapper now suspends the EGL main DC on the render thread
before locking the retained framebuffer and restarts it after detected
framebuffer restoration succeeds. It requests a full desktop redraw and
prevents overlapping EGL teletext transitions. A failed suspension, framebuffer
lock, detected restoration or restart is logged; a failed lock or restoration
does not restart EGL because framebuffer ownership remains uncertain.
This stops and recreates the EGL context, unlike the OpenATV suspension path.
Neither it nor `unlockForEGL()` confirms that TuxTxt closed its descriptors.
This is visual coordination rather than confirmed exclusive display handover;
it has not been validated on the receiver. Default startup still creates the
framebuffer main DC and refuses an EGL trial.
Before manual approval the current trial supervisor treats readiness revocation
as failure; after confirmation it accepts readiness events but does not track
whether the display is ready. An opt-in `--notify-approval` supervisor protocol
sends a separate approval event after automatic confirmation or manual
approval. The experimental EGL DC can use the trial channel to authorize
teletext only after presenting a frame, receiving that event, and configuring a
fatal-error observer. The caller must serialize channel access and arrange its
own fail-safe stop on fatal notification. A failed suspension, framebuffer lock,
restoration or restart then notifies that observer.
The experimental launcher requests approval notification from the supervisor;
the optional main entry now consumes it and authorizes teletext after
acknowledgement. This integration is not yet validated.
An X11 test of the simulated startup connects the real supervisor approval to
the EGL DC, rejects teletext before approval, and checks a redraw after
simulated suspension and restart. The supervisor itself does not verify a new
visible frame after teletext.
The Enigma2 wrapper starts `tuxtxt_run_ui` on another thread and, after it returns,
unlocks the framebuffer and emits `appClosed`. The wrapper ignores the library's
return value. In GLES builds its C++ restoration status is available on the
main thread during `appClosed`, including lock and detected restoration failures.
It resets on each start, which must be serialized through all `appClosed`
callbacks. This is not a teletext success result or confirmation of display
release. `fbClass::lock()` is not a cross-process display-ownership check.
If the teletext worker cannot start after locking the framebuffer and LCD, the
wrapper now unlocks both and emits `appClosed`. The underlying thread state is
also restored after a failed `pthread_create`, allowing a later start attempt.
As a reference, the public
[OpenPLi tuxtxt source](https://github.com/OpenPLi/tuxtxt/blob/1402795d660955757d87967b8ff1e3790625f9c1/tuxtxt/tuxtxt.c#L178)
opens the framebuffer separately, and some early returns after opening it bypass
the normal close. In that source, these include a failure to open an input
device, no usable input device, invalid parameters, and failed initialization;
some later paths may also have opened input or LCD descriptors. Fixing only
the observed no-input case would not establish cleanup on the other paths.
An earlier receiver session reported `libtuxtxt32bpp0` version
`2.0+git82+14027950+1402795d66-r0`, whose abbreviated revision matches that
public commit; the reported SHA-256 of its installed library is
`54aabb6a7e35a56d6c35f15fe48ccf8f39888f32d0203983d78701bca6977e0d`.
The package version alone does not establish that its binary was built from
unmodified source or confirm its exact behavior. A thread completion or
`appClosed` alone must not be treated as proof of display release.
In one reported OpenATV teletext session, an additional `/dev/fb0` and
`/dev/input/event0` descriptor appeared while teletext was open and both were
absent after it closed; the graphics backend during that cycle was not confirmed.
In a second session with a different process ID, the operator reported the
e2egl/GLES backend and correct teletext display, picture and remote control.
An additional `/dev/input/event0` descriptor was absent after closing, but an
additional `/dev/fb0` descriptor remained open on a later check. Three further
cycles in that same process increased the framebuffer descriptor count from
3 to 4, 5 and 6; the operator reported normal picture and remote control.
In another cycle, descriptor 89 appeared while teletext was open and remained
visible afterward; an intervening close and reuse cannot be excluded. These
descriptors reported identical `fdinfo` flags (`02400002`), and the process
reported an open-file limit of 16384. Their source and purpose are not
established. These observations do not cover error exits or prove physical
display handover.
That later session loaded `libtuxtxt32bpp0` version
`2.0+git93+62793290+6279329f89-r0`, SHA-256
`ff5f0ec034b6264ce091b794df49f783d9f851724f0e0abafdb846682642e2ea`,
not the earlier library. Its abbreviated revision matches the public
[OE Alliance TuxTxt source](https://github.com/oe-alliance/tuxtxt/tree/6279329f8920ee961cb445b90fd406ad7ffc27bd).
In that source the normal rendering cleanup overwrites the original framebuffer
descriptor with a newly opened one, then closes the new descriptor. This is a
plausible explanation for retaining one descriptor per cycle, but the package
version does not establish an unpatched binary and the descriptor flags observed
on the receiver require further investigation before attributing the leak.
The reported isolated Linux diagnostic using the corresponding OE Alliance
source retained the original synthetic framebuffer descriptor in all three
cleanup cycles. The tested Linux `libtuxtxt.so` SHA-256 was
`afbde4daa42bd322cfe11dae364d3f042602a93bca3009f157d4f68f6c2b8b63`.
This confirms the behavior of that synthetic cleanup, not the receiver binary
or a complete teletext UI session.
The [inspected OpenATV teletext wrapper](https://github.com/openatv/enigma2/blob/ce26fe9251cc5a6a24ee59d7f2b28b3d0d6eea3a/lib/components/tuxtxtapp.cpp)
locks an existing framebuffer and requests that the native window be hidden;
if there is no `fbClass`, it suspends the main graphics instead. At this
revision the EGL visibility override applies only to the Vu+ MIPS provider, not
the ARM Vu+ provider. The latter is not among the platforms that create an
`fbClass` in the EGL DC constructor, although another instance could exist.
On the suspension path the ARM Vu+ provider destroys its native window while
retaining display registration; OpenATV also retains the EGL display and
context. This is a useful reference for visual coexistence, but neither the
observed working teletext nor a null native-window pointer proves exclusive
physical display release. The exact source and branch exercised by the
receiver were not established.
An [OpenPLi OE Qt integration reference](https://github.com/norhap/openpli-oe-core/blob/8ff2792d3ec0b5f4236c76ec05db782f02a8ef90/meta-openpli/recipes-qt/qt5/qtbase-git/0002-eglfs-brcm-nexus-platform.patch)
describes NXPL registration as exclusive use of a Nexus display and says the
client can use that display again after unregistering. The reference separates
window destruction from platform unregistration. The experimental Vu+ NXPL
provider currently destroys the window on suspend but only unregisters the
platform in its destructor when explicitly enabled. The reference does not
establish that `/dev/fb0` is safe to use, describe failure reporting for the
void unregistration call, or verify its behavior on the receiver. It therefore
does not justify enabling framebuffer handover.
The public Vu+ Duo 4K SE driver archive used by the build
(`libgles-vuduo4kse-17.1-20210527.r0.tar.gz`, SHA-256
`b20224f50c25ac4c6710b3de490667143017ca3306c7d13d4fa476113feff1e9`)
contains EGL and GLES headers but no NXPL or Nexus headers. Its binary alone
does not validate the reference's release semantics. An earlier receiver
snapshot found `libnxpl.so` matched this archive; this does not establish
current installation or runtime behavior.
Public implementations differ: an
[OE Alliance RetroArch context](https://github.com/oe-alliance/oe-alliance-core/blob/d3c15d5d33b2dee93ad9b68340ed6eee565e02d6/meta-oe/recipes-emulators/retroarch/files/bcm_nxpl_ctx.c)
retains native objects until process exit in its classic Vu+ profile, whereas
an [OpenPLi Vu+ Kodi backend](https://github.com/OpenPLi/openpli-oe-core/blob/b36ff8a39b1d4ccd8eb1eb140556c3e2bfe8e63c/meta-openpli/recipes-mediacenter/libkodibackend/files/v3d-nexus.c)
explicitly destroys the window, unregisters the platform and leaves the client.
These are different applications and configurations; neither establishes safe
teletext handover or repeated teardown and restart on this receiver.
An X11 test models visual suspension separately from exclusive framebuffer
fallback: it stops the experimental EGL DC, displays a separate test window,
then restarts EGL while keeping the main-DC registration. It checks stale and
blocked drawing, without granting framebuffer fallback. Unlike the inspected
OpenATV implementation, this test stops and recreates the EGL context; it does
not exercise teletext or establish Vu+ compositor behavior.
An additional test-only coordination model simulates opening and closing an
external UI and checks that failures prevent subsequent transitions or an
unsafe restart. It does not call the real teletext wrapper or implement
framebuffer ownership; explicit cleanup in the test is simulated recovery.
An isolated test also compiles the actual teletext wrapper under renamed symbols
with fake framebuffer, LCD and TuxTxt entry points. It checks its existing
framebuffer lock failure, worker-thread startup and main-loop close notification.
It injects a real thread-creation failure, checks cleanup, then starts the
teletext worker successfully.
The X11 test checks the production wrapper's EGL suspension and restart around
two simulated UI cycles, including a failed worker start, overlapping starts,
failed suspension, lock and framebuffer restoration. It also checks that the
desktop is invalidated and repainted after updates made while graphics were
suspended. It does not access a physical device or establish framebuffer
ownership on Vu+.
An X11 test models a teletext worker that either closes a pipe descriptor or
returns without closing it. The experimental handover restarts EGL only when
the test's simulated release callback confirms closure; it rejects the leaked
descriptor case despite worker completion. The pipe and closure confirmation
are test fixtures, not a way to verify real teletext or Vu+ display release.
The optional `tests/test_tuxtxt_early_exit.sh` diagnostic runs the Linux
`libtuxtxt32bpp` from the private test prefix under Bubblewrap, with a temporary
regular file in place of the framebuffer and no input devices. It requires a C
compiler and a working Bubblewrap user namespace; it refuses to run without the
isolation. The diagnostic checks that the library opened the fake framebuffer,
then reports whether its descriptor remains open after the no-input-device exit.
On the reported Linux run the library returned -1 and the fake framebuffer
descriptor count increased from 0 to 1. This tests that Linux library and path
only, not the receiver binary, display or physical ownership.
The separate `tests/test_tuxtxt_render_cleanup.sh` diagnostic exercises the
OE Alliance library's real rendering cleanup on a synthetic, memory-mapped
regular file in Bubblewrap. It requires the separately built private library
and source revision described above. It simulates cleanup inputs, not the
teletext UI, actual display, or receiver binary.
An EGL startup design must account for these consumers and their
lifetimes, not merely suppress the framebuffer DC. It must select and publish
exactly one usable main DC before desktop consumers can access it, serialize
render-thread startup and shutdown, and preserve the existing framebuffer
path. Failed or uncertain native-display release must not authorize a
framebuffer handover. The existing trial refusal remains in force.
This does not change
normal selection or enable a receiver trial. Its lifecycle must run
on the graphics thread; after suspension, discarded work requires painter state
reset and a redraw with a new painter. EGL painter commands carry an internal
generation without changing the public graphics object layouts; commands from
before or during suspension are discarded after restart. Direct untracked
queued drawing commands for `gEGLDC` are rejected. This does not serialize
real framebuffer users or prove complete plugin ABI compatibility.
Its spinner background is invalidated on suspension; a later increment saves
the current background again, and an obsolete disable cannot restore the old
frame. The X11 test exercises these direct render-thread spinner commands, not
the main DC or the actual receiver.
Its `isPresentingEGL()` status becomes true only after a
successful EGL presentation and is cleared on failure or stop; it does not
prove that a frame is visible on the receiver. It is also cleared while a new
presentation or handover is in progress. An optional readiness observer reports
transitions after successful EGL presentation and on failure or stop; it does
not report framebuffer fallback as EGL readiness or detect a blocked call. A
reported EGL presentation failure revokes readiness before fallback cleanup.
An optional presentation-failure observer runs on the render thread after that
revocation and before cleanup; it can report a fatal trial event without
waiting for fallback. It must not block, throw or re-enter the DC. The callback alone
does not stop the trial or prevent fallback cleanup, and a caller must stop on
notification failure. An opt-in presentation failure policy instead suspends the
DC without attempting cleanup or fallback; its owner must stop it on the render
thread, and the failed DC cannot be restarted or retry fallback. This policy
applies to presentation failures, not EGL startup failure, and does not guarantee
that the trial is stopped or that display ownership is released. The default
behavior remains unchanged. The experimental main entry uses both the observer
and the suspend-on-failure policy.
An isolated nonblocking stop signal can wake a main-loop socket notifier from
the render observer even if the supervisor notification fails. Requests
coalesce; the owner must stop the trial and provide an independent fail-safe
if signaling fails. The notifier and signal must outlive queued callbacks and
are connected to the experimental main entry but are not proven against a stalled main loop.
An experimental asynchronous render dispatch attempts to enqueue without
waiting for the queue mutex or space; success means queued, not completed.
Tests exercise a full queue with the render thread held, and use the main-loop
notification to queue a DC stop on the render thread. A caller must handle
enqueue failure, keep captures alive and monitor completion; this does not
recover a stalled renderer or guarantee framebuffer ownership.
An isolated one-shot stop monitor records successful, failed or timed-out
completion against a monotonic deadline. A test keeps the render thread blocked
while a main-loop timer observes the timeout; a late completion cannot change
that result. The monitor does not itself stop the trial or terminate the process,
and cannot act if the main loop itself is stalled.
The explicitly invoked trial-only emergency policy exits the process with
status 125 if the stop signal cannot be sent, without normal cleanup or
logging from that path. The launcher treats that status as a failed trial.
The experimental main entry uses this policy; it does not prove display release
or physical framebuffer recovery.
An isolated helper sends readiness or revocation bytes over the supervisor's
local socket without blocking or raising SIGPIPE; its caller must stop the
trial on a send failure and prevent descriptor inheritance across exec. X11
tests exercise the helper with the observer. The experimental main entry also
uses the channel. The experimental `gEGLTrialChannel` validates and owns the readiness
socket and acknowledgement pipe, protects them across exec and closes them on
notification failure. A nonblocking acknowledgement check detects an invalid
reply or a closed supervisor pipe; the caller must keep checking and stop the
trial on failure. The acknowledgement only confirms receipt of readiness, not
manual approval. A separate X11 test
connects that channel and observer to the real supervisor and exercises manual
approval, revocation, cancellation and a fatal presentation failure after
approval using a simulated operator. Additional scenarios deliberately omit the
fatal notification to test local stop success, failure and a simulated blocked
native cleanup after approval, then exit with status 125. The timeout exit is
test-only and is not connected to the main renderer. This omission is not a replacement for notifying
the supervisor promptly. It does not test the actual receiver. This test paints and
updates a real `eWidgetDesktop` and root widget
through the experimental DC; it does not replace the main `gMainDC` or test
resolution changes, the crash screen or framebuffer ownership. With shaders
enabled, the default main process validates and adopts the supervisor
descriptors before initializing graphics, then refuses the trial. The optional
main entry requires guarded mode and adopts those descriptors before graphics
initialization. Normal framebuffer startup is unchanged.
An isolated fixed-resolution gate accepts the current mode only. A changed or
invalid mode revokes readiness and permanently suspends that DC; its caller must
stop the trial instead of resizing the desktop. The `gMainDC` resolution method
routes requests to this gate on the render thread. Tests exercise it with an
isolated main DC and supervisor cancellation, not real startup or skin changes.
An optional resolution-failure observer is called once after drawing is
suspended, including before the first frame; the caller must arrange trial
termination. A test connects it to a fatal supervisor notification and a local
stop signal; the experimental main entry uses the same notifier.
The experimental `gEGLTrialNotifier` shares that notification policy: channel
failure or a fatal event requests a local stop, and failure of the stop signal
terminates the trial process. The caller must keep it, the channel and signal
alive through all observer callbacks and serialize channel access. It is wired
only into the experimental main entry.
`stopForFramebuffer()` checks native
display release after teardown and blocks EGL restart until
`finishFramebufferHandover()` is called on the render thread. Neither call
locks the framebuffer; the external user must release its lock before finishing
the handover. These calls are not connected to teletext.
The experimental `gEGLFramebufferHandover` sequences these calls with injected
framebuffer acquisition, release/restoration and restart callbacks. A busy
framebuffer keeps EGL stopped; uncertain failures require external recovery.
Its success only permits the GUI caller to request a full redraw. All calls
and callbacks run on the render thread; the caller must separately serialize
all framebuffer users and drawing producers. Tests use mock framebuffer
callbacks, including a competing user on a separate thread. They do not prove
serialization of the real users or drawing producers. The real `fbClass`
cannot yet confirm the required restoration,
and this protocol is not connected to teletext or the main display.
An experimental, explicitly called `gFBDC::presentEGLFallback` can copy a
software ARGB8888 frame to one or two existing framebuffer pages and request a
blit after EGL teardown. It requires exclusive framebuffer ownership, rejects
unsupported modes and acceleration paths, and is not connected to the main
output. Copying visible pages can tear. Tests use memory-backed pages; actual
framebuffer handover, visibility and Vu+ hardware remain unverified.
The graphics tests compare public object sizes, including `fbClass`, and the
opcode payload offset with and without the experimental shader macro. A
separate test compiles a snapshot of the `gDC` declaration from `0d4de00` into a shared test plugin,
loads it dynamically, and checks selected symbol resolution, virtual calls and
destruction in both directions against the current code. The same check can
also run in an isolated host with mock `gDC` and `gRegion` implementations;
that host does not validate the actual Enigma2 implementation. A compile
check also preserves selected opcode values from that baseline when
`USE_LIBVUGLES2` is defined. Compared with pre-EGL `develop`, the `gDC`
virtual table and these conditional opcode values differ. These tests do not
establish complete plugin ABI compatibility, compatibility with older builds,
or compatibility with the target ARM toolchain.

An isolated experimental trial supervisor is tested independently and installed
only with `--enable-gles-shaders`. The launcher can consume a one-shot trial
request and supervise that GUI process; no menu currently creates requests and
the main renderer remains framebuffer. An experimental request is refused
before graphics initialization and the launcher returns to framebuffer.
A trial applies to one session only. It
cannot recover from a kernel or system-wide hang. The launcher requests the
supervisor's `--manual-confirm` and `--notify-approval` modes: after the child signals readiness, a private
session FIFO accepts a separate operator approval. Until that approval arrives,
the trial remains unconfirmed and subject to its original deadline; closing the
child readiness channel or sending another byte cancels it, except for an
explicitly enabled heartbeat described below. In manual mode, the
supervisor creates a private `cancel` FIFO in the session directory after
starting the child. Writing any byte requests cancellation before or after
approval, even after the child has announced normal channel closure. The
supervisor stops the child and returns the failure status to the launcher.
After approval, an explicit fatal event or unexpected channel closure also stops
the trial, but ordinary readiness changes do not. A normal shutdown must send
the clean-close event before closing the channel. This is a logical fallback
only, not proof that the display or a system-wide hang can be recovered.
If the supervisor is killed abruptly, its child can remain alive while the
launcher decides to restart in framebuffer mode. The current launcher does not
verify that an orphaned child has exited, so it must not be relied on for a
hardware trial. A separate Linux experiment retained an advisory `flock` in a
simulated child after killing its simulated parent; another acquisition failed
until the child closed its descriptor. This is not integrated into the launcher
or supervisor and is not sufficient by itself: descriptor lifetime, startup
races, lock-file identity and SysV respawn still need a fail-closed design.
The proposed guard is a persistent, explicitly provisioned latch, armed before
starting any graphics process and checked before any subsequent graphics startup,
including on launcher respawn and reboot. An armed, missing, unreadable or
invalid guard state must not be interpreted as permission to start framebuffer.
Its creation and updates must be atomic and durable, and concurrent launchers
must be serialized across the check and startup; a replaceable lock file or
inherited descriptor alone cannot establish that guarantee. The guard must be
stored in a protected persistent location available at the time of the check.
Enforcement must precede every possible display use, not just the Enigma process:
an unguarded launcher can show a backdrop before starting the supervised child. It must
also account for SysV respawning the launcher and for other display users outside
the launcher; blocking one child alone cannot establish exclusive screen ownership.
A candidate parent such as `/var/lib` requires verification on each installed
image, including its resolved mount, ownership and permissions, as well as the
filesystem and storage durability guarantees. Temporary mounts are unsuitable.
On the operator's reported Vu+ Duo 4K SE, `/var` and `/var/lib` currently
resolve to ordinary root-owned mode-0755 directories; the current mount
information places them on the read-write ext4 root, while `/run` and
`/var/volatile` are tmpfs. The reported S-runlevel configuration starts
`mountall` at S03 and volatile setup at S37, before the bootlogo at S70.
This current snapshot and configured order do not prove that the same mount was
available or writable at S70, or that writes survive power loss. A future
guard must fail closed if its expected storage is unavailable or substituted.
The inspected OpenPLi build metadata also lists `/var/volatile` as tmpfs and
includes Dropbear in the image; that is build metadata, not proof of the
installed image or of recovery access. In a later read-only receiver snapshot,
the operator reported `S70bootlogo` and `S95local` in `rcS.d`, followed by
`S01networking` and `S10dropbear` in both `rc2.d` and `rc3.d`.
`/etc/default/rcS` reported `SULOGIN=no`, `DELAYLOGIN=no`, `VERBOSE=no` and
`FSCKFIX=yes`. Dropbear was present, but the reported `ps` search showed no
Dropbear or sshd process. This does not establish whether another access method
works or why no SSH process appeared.

In a separate read-only snapshot while openATV 8.1.0 beta was running in slot 3,
the operator reported `STARTUP_1`, `STARTUP_2` and `STARTUP_3` selecting
`/dev/mmcblk0p9` with `rootsubdir=linuxrootfs1`, `linuxrootfs2` and
`linuxrootfs3`, respectively. The running image's mount information showed
`/boot` mounted from the root of that ext4 filesystem and `/` from its
`/linuxrootfs3` subdirectory. A location under `/boot` is therefore a candidate
shared namespace for these observed slot entries, not an independent partition.
This does not prove that other images mount or enforce it, that it is available
before graphics initialization, or that its contents survive updates,
restores, reflashing or power loss. A privileged actor or image can replace the
anchor or bypass its checks. No anchor was created or receiver configuration
changed.

The openATV image's package metadata identifies `ofgwrite` revision
`83f36e28d7`. In the corresponding
[source](https://github.com/oe-alliance/ofgwrite/blob/83f36e28d7c6f468576020b6d53075836a9d114a/flash_ext4.c),
the tar rootfs path removes and extracts a selected subdirectory when the
running root has `rootsubdir` and its check is enabled; otherwise it targets
the remounted filesystem root. In one non-running-slot mount path, an `EINVAL`
mount failure can also trigger formatting of the target device as ext4; see
[`ofgwrite.c`](https://github.com/oe-alliance/ofgwrite/blob/83f36e28d7c6f468576020b6d53075836a9d114a/ofgwrite.c).
The matching
[OpenATV flash manager](https://github.com/openatv/enigma2/blob/ce26fe9251cc5a6a24ee59d7f2b28b3d0d6eea3a/lib/python/Screens/FlashManager.py)
selects different `ofgwrite` options according to the multiboot situation.
This conditional source analysis is not proof of which branch ran during the
operator's installation, that the installed binary has no build patches, or
that a shared anchor survives all operations. The supplied USB archive also
contains a `mkpart.update` marker whose text says it forces partition creation
and a kernel update; the marker alone does not establish what the installed
recovery implementation does. In the inspected OpenPLi metadata, `ofgwrite`
uses `AUTOREV`, so its effective revision must be established separately.

The operator confirmed the current console is accessed through Telnet. A
subsequent read-only snapshot showed TCP ports 22 and 23 listening; it did not
identify their owners or establish that SSH authentication works. `rc2.d` and
`rc3.d` both list `S01networking`, `S10dropbear` and `S20inetd.busybox`.
The reported `inittab` has `rcS` as `sysinit`, level 3 as the default,
`rc 3` as a wait action and the GUI as a level-3 respawn. Thus neither the
current Telnet session nor a listening port proves that either service would
be available if an earlier boot phase failed or blocked.
Another read-only `netstat` query identified Dropbear as the process listening
on port 22, despite the earlier `ps` search returning no match. The reason for
that discrepancy is unknown; listening alone does not establish that the
operator can authenticate or recover from a failed boot over SSH.
The operator subsequently reported a successful SSH login during normal
operation. The authentication method was not established, and this result
does not demonstrate that SSH would be available during a blocked boot.

A later read-only receiver snapshot listed `ttyS0` as a kernel console in
`/proc/consoles`; no `console=` token appeared in `/proc/cmdline`. The filtered
installed `inittab` showed `sulogin` entries for runlevels S and 6, but no
active entry whose command contains `getty`. This identifies neither an
accessible physical connector nor an operational serial login or recovery
route, and the inittab filter does not rule out login mechanisms configured
elsewhere. In particular,
a registered kernel console is not by itself proof of an interactive shell
or access while `rcS` is blocked. No serial connection or boot failure was
tested.

If a new S70 check waits indefinitely before the system reaches the later
runlevel, networking and Dropbear that have not already started will not be
started by those later scripts. A nonblocking refusal is also insufficient by
itself: the previously inspected SysV runner does not explicitly stop on each
script's failure. Neither continued SSH access nor a recovery route independent
of graphics has been demonstrated. A safe design must block graphics without
assuming that a frozen boot phase provides remote recovery.

The inspected OpenPLi networking init script at build revision
`2875f36520013385b0e2be522e6405d89daacd03` attempts `ifdown`, a flush of
global-scope addresses and `ifup` for each selected `auto` interface at start. The
Dropbear init script in OpenEmbedded revision
`1dc4b90903b014a610c753ce0cc65b343a17796b` checks configuration and daemon
availability, may generate a host key if absent, and starts the daemon using a
PID file. The operator's subsequent read-only receiver hashes match the
original Git blob bytes of both inspected scripts: networking SHA-256
`19775bfc6c76b04d2f5d44f24a93e40e3769a3a2052965eaa9ae24adde20d6c0`,
Dropbear SHA-256
`b95c48d8e9c66a50e9a113501f3d2ea94168a81c0b5e315eb56d3ebfcc14dffb`.
This does not establish the installed scripts' provenance, effective
configuration or successful execution during a blocked boot. Running
networking early and then again at the existing runlevel could disrupt a
recovery connection; moving or duplicating these scripts also leaves network,
authentication, storage and boot-order prerequisites unproven. No script
was run or changed as part of this investigation.

A possible recovery design for a separately selected experimental image would
start a supervised, non-graphical recovery service before S65 without waiting
indefinitely for network initialization. It would retain the existing
authentication and host-key checks, rather than introducing an unauthenticated
rescue endpoint. Starting the service is not the same as proving that an
operator can reach and authenticate to it.

Such a design would need a single, coordinated owner for network initialization
across early boot and the later runlevel. In particular:

* A later runlevel must not blindly run the current networking script while an
  early attempt is active or might have established a recovery connection.
  A marker or stale PID alone cannot prove that initialization has completed.
* If early setup fails, hangs or its owner dies, graphics remain blocked; the
  system must not infer that networking is safe to restart or that recovery
  is available. The response to uncertain network state still needs a design.
* If `rcS` itself blocks at S65, the recovery service must remain independently
  schedulable and reachable without waiting for later runlevel scripts. If the
  machine or storage is stalled, software supervision may also be unable to
  act; no recovery guarantee follows.
* Successful SSH authentication from an independent client, using the expected
  host identity and without resetting the connection during the runlevel
  transition, would be necessary evidence for that tested scenario. It would
  not prove graphics release, recovery from other failures or durability.

This is a set of design constraints, not an implemented service or a device
test. The required coordination, failures before the service starts, and the
existing graphics-guard and S65 limitations remain unresolved.

The local OpenPLi Vu+ multiboot sources describe another recovery candidate,
not an independent recovery guarantee. `VuplusKexec.py` constructs a slot-0
`STARTUP_RECOVERY` using the configured root device; the Duo 4K SE machine
configuration at build revision `2875f36520013385b0e2be522e6405d89daacd03`
names `/dev/mmcblk0p9`. The local `vuplus-kexec` recipe packages a startup
archive, whose Duo 4K SE file has SHA-256
`de2737ef9f5e974de5f17a886135146f1ab51f67ae7d1ce6e342bc6de695cc77`.
Its `init` script was inspected as archive data, without executing it. It
mounts the initial root, reads `STARTUP_ONCE` or `STARTUP`, and treats
`linuxrootfs0` specially: unlike other slots, it does not bind a slot
subdirectory before `switch_root`. For a selected subdirectory missing on
the initial root it falls back to that root, not necessarily to a guarded
graphics path. Accordingly, a recovery root at the shared filesystem root
would still share the storage and parts of the boot chain with the other
slots; a fallback must not be assumed safe for an experimental trial.

The local OpenPLi flash-protection code checks for a slot-0 kernel and init
before selecting recovery while flashing, but those file checks do not prove
the recovery image boots or remains reachable after an early hang. These local
sources alone do not establish the installed OpenATV recovery entry. A
subsequent read-only receiver snapshot reported
`kernel=/zImage root=/dev/mmcblk0p9 rootsubdir=linuxrootfs0` in
`/boot/STARTUP_RECOVERY`, and the same SHA-256 as the local archive for
`/boot/STARTUP.cpio.gz`. This confirms the observed entry refers to the same
partition as slots 1-3 and that the archive bytes match; it does not establish
that this archive was used on this boot or that recovery works. Neither an
accessible out-of-band selector nor recovery when the shared partition or boot
chain fails has been verified. Do not invoke multiboot initialization or
change boot entries as part of this investigation.

For an external-media recovery candidate, the
[Vu+ Duo 4K SE product page](https://www.vuplus.de/en/duo-4k-se) identifies
USB ports and eMMC storage. A
[community guide for this model](https://www.enigma2.net/tuto-how-to-flash-vu-duo-4k-se-with-usb/)
describes selecting a USB image update from a prompt on the receiver's front
display using its power control. This is a third-party description of a
firmware reflash, not proof of an interactive rescue shell, non-graphical
operation, preservation of existing slots or successful recovery on this
receiver. It still depends on the receiver's update boot chain and working
hardware. The operator has not tested this route for the failure scenarios
under study. The OpenATV archive's `mkpart.update` marker and the potential
for storage reinitialization make an unplanned flash especially unsuitable
as a validation step. Any future hardware test requires a separate plan,
verified backups and explicit approval; do not insert update media or reboot
for this investigation.

Backup and recovery preparation, before any experimental receiver trial:

1. Inventory the images and data that the operator wants to preserve: each
   slot and its version, boot and recovery entries, settings and channel
   lists, installed extensions and other user data. Identify recordings and
   any storage that must not be modified. The observed OpenATV USB archive
   is an installation image, not a backup of these items.
2. Select independent storage and an appropriate backup method for each
   category and slot. The inspected OpenPLi settings backup defaults to
   selected configuration paths, not a complete image or partition backup;
   the installed OpenATV tool and its selection have not been assessed.
   Settings may contain passwords or other sensitive data: keep backups
   private and do not post their contents in chat. Do not copy or restore
   guard state as though this establishes its identity or a safe READY state.
3. Before relying on any backup, verify that it is readable, identify its
   source and scope, and check independently stored copies. Archive integrity
   or a matching checksum alone does not prove authenticity, completeness,
   bootability or a successful restore. A restore rehearsal on a separately
   approved isolated target would provide stronger evidence than file checks;
   no such target or rehearsal has been established.
4. Record a receiver-specific recovery procedure and its prerequisites,
   including the appropriate image, affected storage and slots, accessible
   operator controls, power and independent access to the backups. A USB
   reflash is potentially destructive and depends on a working update boot
   chain; do not assume it preserves slots or the guard. If graphics, storage
   or boot selection fails before an operator can reach recovery, the outcome
   remains unknown. Restoring an older image could also bypass experimental
   safeguards.
5. Treat recovery as unverified until the operator explicitly approves a
   separate, bounded validation plan and its results are checked. Do not
   install or activate experimental EGL solely because an image, backup or
   USB update procedure exists; the trial acceptance conditions below still
   apply. No backup, restore, update-media preparation or receiver reboot was
   performed for this plan.

The operator's local OpenATV Duo 4K SE USB ZIP was read on the development
computer only: all ZIP members passed CRC validation and the archive SHA-256
was `547da2bc408c45248be435811bad83a036acb118aa9bafbf87bd80ac33b00125`.
This is a fingerprint of that local file, not a comparison with an
independently obtained publisher checksum or proof of a bootable image.
The operator reports having backups of settings and channels and a USB image
from the normal Wrynose branch. Their precise coverage, independent storage,
readability and the USB image's provenance have not been verified. A normal
installation image is not evidence of a complete backup of every slot.

On the operator-identified USB volume, a read-only inspection found the
`vuplus/duo4kse` rootfs, kernel and initrd files and `reboot.update`; no
`mkpart.update` or `force.update` was present at inspection time. Reading the
entire rootfs bzip2 stream and its tar headers succeeded. Its metadata reports
`wrynose`, `develop` and `vuduo4kse`; the rootfs archive SHA-256 was
`21d3b4b6f3614515934ae647cec079e457bb0fc05c1063af078df34e17c598fa`.
These checks do not prove the image's provenance, bootability, preservation of
slots or safety for flashing; the absence of a marker does not establish flash
behavior. The operator also identifies this volume as containing the settings
and channel backup. Keeping the image and only backup on one volume would
leave a shared failure risk. The checked top-level `backup` and `imagebackups`
directories contained no entries. The operator then identified a backup
archive at the volume root; its existence and size were checked, but its
contents, integrity and coverage were not. No USB files were modified.
The operator also reported a same-named archive of the same size under
`/media/hdd/backup` on the receiver, with that directory on `/dev/sda1`.
Windows reports the development computer's F: as a removable drive. Matching
SHA-256 checksums were subsequently reported for both copies after operator
approval. This supports byte identity, not integrity of the original backup,
successful restoration, coverage or independent physical storage. No backup
contents were displayed or transferred.
The F: copy was then read without extraction: its gzip stream and tar headers
were readable, and regular files for settings, a channel database and bouquet
lists were present at standard paths. This does not establish their semantic
correctness, completeness, compatibility or successful restoration. Windows
reports F: on a USB bus, and the operator confirms it and the device mounted
at the receiver's `/media/hdd` are physically distinct. This does not establish
their long-term durability or eliminate other shared risks.
With explicit operator approval, a local temporary test copied 218 selected
regular settings, channel database and bouquet files from the F: archive and
compared each copy with its archive data. The temporary directory was removed
afterward. No file was applied to a receiver or its contents displayed. This
checks byte-for-byte copying of the selected files only, not the remaining
backup, file ownership and permissions, semantic correctness or a real restore.

The operator identified a separate Edision OS mio 4k plus running a recent
Wrynose develop image as a possible restore-test receiver, and reported that
it is dedicated to testing with USB flashing as a recovery route. It is not
the Vu+ target: the local machine definitions specify different chipsets,
storage layouts and EGL providers. Results on it would not prove Vu+ boot,
graphics release or hardware recovery. Its USB recovery has not been tested
for this scenario, and the availability and validity of its own backups
remain to be established.

The local OpenPLi settings restore implementation extracts the selected
archive into `/` and stops Enigma2; one path also writes video settings.
Its default backup selection includes network configuration, so a wholesale
cross-model restore may affect more than channels and may disrupt access.
The installed implementation and archive's full contents have not been
verified to match those local sources. Do not run that restore, copy files,
stop Enigma2, flash or reboot either receiver without an agreed test scope,
target-specific rollback plan and explicit approval for those actions.

For the Edision test, the operator selected channels and bouquets only and
reported an external backup of that receiver's own settings and channels and
a model-specific USB recovery image. Those artifacts and their restoration
have not yet been verified. A candidate plan must identify and verify the
target, establish a rollback for every changed channel file, leave unrelated
settings and network files untouched, and verify both imported lists and the
rollback. The local Enigma2 source contains a services/bouquets reload menu
action, but its availability and behavior on the installed Edision image have
not been checked. Reloading alone does not make file replacement atomic or
prove that a channel can be tuned. No receiver-side restoration test has been
authorized or performed. In the operator's read-only identification attempt, the
purported Edision returned `dm8000` from `/proc/stb/info/model` and `armv7l`
from `uname -m`. The operator indicated `/usr/lib/enigma.info` as the model
metadata source and reported its `machinebuild` as `osmio4kplus`. These
observations alone do not authenticate the target.

A read-only local check of the Vu+ archive identified `lamedb`, two bouquet
indexes and 213 user-bouquet files. The 213 distinct bouquet references
recognized by the check all had corresponding files in the archive; no
`alternatives.*` files were found. This limited reference check does not
validate every service, tuner configuration, URL or the target's compatibility.
No channel names or file contents were displayed, and nothing was copied to
the Edision receiver.

The operator identified an Edision backup dated 2026-11-29 on a removable
computer drive. Its gzip stream and tar headers read successfully, and it
contains regular settings, channel database and bouquet files at standard
paths. It has not been restored or compared with the current receiver state;
the operator reports no channel or bouquet changes since it was created.
Before an import, a target-specific rollback must account for the original bytes,
metadata and existence of every affected file, including files added by the
test, and for potential writes by the running GUI. A backup archive being
readable is not proof that the rollback will work.
In a subsequent read-only comparison, the current Edision `lamedb` and
`bouquets.tv` hashes differed from that archive while `bouquets.radio` matched;
the current `bouquets.tv` mode was also different. The cause was not
established. The older archive must therefore not be treated as an exact
rollback of the receiver's current state. No channel files were modified.
The operator then created a new Edision backup on the removable computer
drive. Its gzip stream and tar headers read successfully, and its three
corresponding files matched the preceding receiver hashes and modes. The
archive also contains 224 regular user-bouquet files. A subsequent comparison
of 228 selected regular channel files matched an aggregate of names, contents
and modes between the archive and the receiver. This sequential check does
not prove an atomic snapshot, check ownership or ACLs, validate unselected
files or demonstrate an actual rollback.

For the tentative Edision test the operator selected one bouquet rather than
the entire Vu+ list, with manual network transfer using WinSCP over FTP.
FTP is unencrypted and a bouquet can contain private information; no
transfer has been performed. A candidate design would
use a previously absent test filename, retain the Edision service database,
and add only a reference in the corresponding bouquet index. A successful
test would check that the imported list appears, and, where a compatible
tuner and service are available, that a service can actually be tuned.
The rollback must remove the test file and restore the original index without
overwriting intervening changes, then reload and check the original list.
The exact file, transfer method, installed reload mechanism, metadata handling,
concurrent writers and rollback mechanics are not yet established. In
particular, a hash check followed by a write is not an atomic comparison and
cannot by itself rule out a concurrent update. No live import or rollback has
been approved or run.

A limited offline search of the two backup archives found 61 small TV bouquet
candidates containing only recognized simple DVB service references and no
recognized URL or nested-bouquet markers; 60 had all parsed service identifiers
present in the Edision backup's v4 service database. This is a conservative
pattern check, not proof that the files contain no private information, that
the receiver can tune those services, or that its live database is unchanged.
With explicit operator approval, one candidate containing a single recognized
DVB reference was copied byte-for-byte to a temporary file on the development
computer for private review. With separate operator approval, it was then
transferred by the operator over FTP to `/tmp/userbouquet.egltest.tv` on the
Edision; the operator-reported checksum matched. The file initially had mode
`0644`; with separate approval the operator changed it to `0600`. The local
temporary file was removed after its checksum was verified. Removal of the
remote temporary file remains unconfirmed. Its service identifier occurs
in the Edision backup, not necessarily in the current live database. No
configuration or bouquet index was changed.
On the running Edision, the operator reported seeing a services/bouquets
reload option in the channel-list menu. It was not invoked or tested, and
the inspected source file was not available at the checked installation
path. Its exact behavior and effect on in-memory edits remain unknown.
In the local Enigma2 source, `reloadBouquets()` can rewrite bouquet indexes
and either attach or rename unlinked bouquet files, depending on configuration;
service-list reload can also update an older LCN database. Thus rollback may
need more than the proposed test file and TV index. A limited textual check
of the recent Edision backup found no directly unlinked TV or radio bouquets
and no `lcndb` member. That is not proof of the current live state, the
installed binary's behavior or absence of other side effects. Do not execute
the reload as a supposedly read-only check.
The operator subsequently reported `/etc/enigma2/lcndb` absent and an
`osmio4kplus` metadata value. The running image's inittab respawns
`/usr/bin/enigma2.sh`; a process listing returned no matching line, which does
not prove that Enigma2 is stopped. No attempt was made to stop the GUI or
change its startup.
The local channel-selection implementation also reloads bouquets while
creating one through the GUI, so the GUI alone does not eliminate the reload
side effects. Recreating a service in the GUI would be a semantic test, not
a byte-for-byte restoration of the staged archive file. Neither method has
been validated against the installed image or approved for modifying its
channel configuration.
The local DAB scan code calls `eDVBDB.addOrUpdateBouquet`, and the SWIG
interface includes its declaration; availability in the installed Osmio
image has not been checked. The local implementation flushes the index and
bouquet separately, and the bouquet writer serializes lines with CRLF.
The staged test file was checked locally and contains two LF endings and no
CR; that writer therefore cannot preserve its bytes exactly. In-process
editing is not evidence of an atomic import or rollback.

One test-only runlevel model invokes the actual boot policy, omits simulated
S70 display actions even on refusal, and then records simulated S95, networking,
Dropbear and inetd events before three protected GUI attempts. An armed,
invalid, missing or busy guard blocks all three attempts; a ready guard permits
one simulated GUI and blocks the next two. The model also forces only the S70
policy invocation to fail while the GUI's own policy remains available: the
later GUI starts, showing that merely continuing without retaining the earlier
failure is insufficient. These are ordered event markers, not real services,
SysV scripts or display operations. They do not prove bounded filesystem I/O,
SSH availability, S65 safety or a safe handoff after an S70 failure.
A second test-only model reads the CI kernel's real boot ID, records pending
before its simulated S70 policy check and requires an exact current-boot
confirmation before calling the experimental GUI startup. Missing or older
confirmation, interruption after recording pending, and a failed policy block
the GUI while simulated service events continue; success permits one GUI and
the actual armed guard blocks the next attempt. As a counterexample, if an
earlier S70 already confirmed this same boot and a repeated S70 dies before
replacing that confirmation with pending, the model starts the GUI despite the
failed repeat. This sequential fixture is not installed, does not execute SysV
or actual services, and does not provide atomic updates, safe concurrency,
durable failure recording or a solution for early termination.

**Receiver trial decision: not ready.** Development and CI can continue
without installing these prototypes. Before proposing any receiver trial,
the following remain explicit acceptance conditions:

1. Cover S70, every GUI respawn and every other display-affecting entry,
   including the unresolved S65 Vu+ components. Selection loss, helper failure,
   interruption, repeat attempts and concurrent requests must not permit an
   unprotected graphics start. Existing confirmation models do not meet this.
2. Provide an independently verified, non-graphical recovery path without
   depending on an indefinitely blocked `rcS` completing. Current SSH and
   Telnet access during normal operation is not evidence of failure recovery.
3. Establish trusted state identity, permissions and durability across the
   actual storage and lifecycle, including interrupted writes, reboot, image
   updates and rollback. Missing or uncertain state must not recreate READY.
4. Account for surviving or escaped graphics users and establish display
   hardware release independently. Process exit, an empty modeled group,
   subreaper adoption, reboot or a status code alone is not sufficient.
5. Validate any candidate in isolated tests and CI before seeking explicit
   approval for separately planned hardware work. Until the recovery criteria
   are met, do not install, activate or automatically fall back to framebuffer
   on the receiver.

Further investigation must account for the identified S65 components and
other possible display users; confirmed behavior must remain separate from
unknown vendor-binary behavior.
Updates, reflashing or restoring an older image can remove or revert guard state;
they must not silently recreate a READY state or bypass recovery.
Reaping the direct child or receiving a supervisor status does not establish
that other display users have stopped or that the hardware released the screen.
Until those conditions can be verified, recovery must remain blocked pending an
explicit, independently verified recovery procedure. This guard is a design
only: no provision, enforcement or recovery mechanism has been integrated.
An isolated prototype can explicitly provision and arm a private persistent
state file while holding a nonblocking exclusive lock. It refuses missing,
invalid or replaced state files, reports write/sync errors and has no disarm method.
The prototype requires a trusted parent path and exclusive, explicit
provisioning; all participants must preserve the directory and state file, check
the state and hold the advisory lock across the protected graphics transition.
It is not installed or called by the
launcher, does not identify surviving children or verify screen ownership, and
does not provide recovery or establish reboot durability on the receiver.
Source inspection identifies a separate directory-identity limitation: the
prototype checks the state name relative to an already open directory descriptor,
but does not compare that directory with the path on subsequent checks. If a
write-capable actor renames the entire directory and explicitly provisions a
new READY guard at its former path, a later caller would open a different state
file and lock. The original owner could still hold its old lock. This scenario
violates the prototype's trusted-parent and directory-preservation assumptions;
it does not imply that ordinary launches automatically reprovision state. A
Linux CI test holds the original armed lock, confirms a wrapped simulated
command is blocked before replacement and while the path is missing, then
explicitly provisions a replacement and observes that the simulated command
starts while the original lock remains held. Both state files end armed. The
test does not execute graphics, change the receiver or reproduce an update or
rollback. A path check alone would leave a check-to-use race; safe state
identity across replacement, updates and rollback remains an integration
requirement.
An isolated test models a separate authoritative anchor with the same guard
and wrapper: a replacement primary directory cannot start the simulated command
while the anchor is locked or after that anchor remains armed. Replacing and
explicitly reprovisioning the anchor itself permits the command, even while
the old anchor is locked. This model assumes every starter checks the same
anchor and does not establish a protected location, atomic provisioning,
reboot durability or safety on the receiver.
The prototype also has a read-only diagnostic:
`python3 tools/egl_trial_guard.py <guard-directory>`. It reports READY, ARMED or an unknown state on error or
lock contention. It exits with 0 for READY, 1 for ARMED and 2 for an inspection
error. It opens the file with the same permissions and lock as the prototype,
but never modifies or clears it. Its result is only a snapshot, not permission
to start graphics or evidence that the display is released.
The experimental bootlogo integration uses a separate `BOOT1` transition
before running the initial logo. It returns to READY only after that bootlogo
command succeeds; interruption or failure leaves subsequent guarded graphics
blocked. It never clears ARMED after an EGL trial. This new transition has not
been tested on Linux or on the receiver, and does not prove display release.
An independent experimental wrapper, `tools/egl_trial_guarded_launch.py`, is
for simulated commands only. It arms the existing guard before launching and
holds its lock while waiting for the direct child; it never provisions or
clears the guard. It reports an error if inspection, arming or process startup
fails with exit status 125, and returns the child's exit status (128 plus the
signal if signalled). A child can also exit with 125. Its status is not
evidence that graphics are safe. It does not forward signals,
stop surviving children, verify screen release or handle SysV recovery. Neither
the wrapper nor the guard is installed or integrated with the real launcher.
For simulation the wrapper sets `E2EGL_GUARDED_SINGLE_PASS=1`; the launcher
honours it by skipping the launcher's backdrop and pre-start hooks, refusing
framebuffer startup without a prepared trial, and refusing a second loop
iteration. A
guarded session also refuses exit code 44's MICOM upgrade actions before
`fbclear` or `showiframe` can run. Other post-exit actions and external display
users remain outside the scope of this experimental protection. A
subsequent guarded invocation still encounters the armed state. The flag is
not proof that the wrapper is present and does not protect arbitrary commands;
normal launcher behaviour is unchanged when it is absent. This is not a
hardware-ready integration or a recovery procedure.
Another process test interrupts the owner after a partial state write or after
arming. In both cases a simulated restart is blocked before starting graphics.
This tests process termination, not power-loss or storage durability.
Two independent simulated launchers also compete from READY: only one arms the
guard and starts, while the other is blocked; after release the guard stays armed.
This tests cooperative processes on the host, not actual SysV startup or Vu+.
An isolated process test arms the guard before starting a simulated child, kills
its simulated launcher and confirms the child remains responsive. Independent
simulated respawns then refuse to start framebuffer, including after the child
announces its exit; the guard remains armed. This is not a test of the actual
launcher, SysV init or physical framebuffer recovery.
Other tests run actual launcher functions and the supervisor under the
independent experimental wrapper, then kill the supervisor before or after
approval while a simulated child remains alive. The launcher requests a restart,
but another wrapper invocation blocks it. However, a separate simulated test
confirms that an internal restart within the already wrapped launcher bypasses
the wrapper if the single-pass flag is removed: simulated framebuffer starts
while the orphan remains responsive. Tests using the actual guarded loop
entry block that internal restart before and after approval. Additional tests
kill the wrapper first, confirm that the guard remains armed and blocks another
wrapper, then kill the surviving supervisor. The orphaned simulated launcher
still refuses an internal restart while its simulated child remains responsive.
These tests do not establish recovery or protect non-cooperating display users.
Further simulations start a fresh unguarded launcher after the wrapper and
supervisor die, before and after approval. Although the guard remains armed and
the orphaned child responds, the actual backdrop block and launcher functions
start simulated backdrop and framebuffer processes. This models a bypass of the
wrapper, not an actual SysV respawn: the full launcher and receiver are not run.
A separate test-only init simulation always invokes the protected wrapper and
retries twice after it is killed. Both retries encounter the armed guard before
the actual backdrop block or simulated GUI can start again, while the first
simulated GUI is still responsive. A missing wrapper also fails rather than
falling back to the unguarded launcher. The retry loop is bounded only for the
test; it neither changes SysV nor establishes how a real system should report
or rate-limit repeated failures.
A further negative simulation runs a separate, unguarded boot graphics command
with an already armed guard. Its simulated child remains responsive even though
the protected GUI entry is blocked: protecting that entry alone cannot control
an earlier or independent display user.
In the separately inspected OpenPLi build source, the
[bootlogo recipe](https://github.com/norhap/openpli-oe-core/blob/2875f36520013385b0e2be522e6405d89daacd03/meta-openpli/recipes-openpli/bootlogo/openpli-bootlogo.bb)
registers an S-runlevel boot script which invokes `showiframe`. Its
[generic implementation](https://github.com/norhap/openpli-oe-core/blob/2875f36520013385b0e2be522e6405d89daacd03/meta-openpli/recipes-multimedia/showiframe/showiframe/showiframe.c)
opens the DVB video device and forks, so the caller's exit does not establish
that the child has finished. The image's actual installed provider, startup
order, other display users and hardware effects still need verification on the
receiver. This simulation does not run that boot script or access video devices.
On the operator's reported Vu+ Duo 4K SE, `/etc/rcS.d/S70bootlogo` points to
`/etc/init.d/bootlogo`. The installed script's SHA-256 matches the supplied
Wrynose bootlogo script; it can change console and video settings before
launching `showiframe` in the background and can also invoke `displayvfd` for
the front panel. The receiver reports `showiframe` package version `1.4-r4`; this alone
does not prove that its binary matches the generic source above, or that its
video and front-panel operations share the EGL display resources.
The installed S65 Vu+ platform script precedes that bootlogo. If `/dev/brcm0`
is absent it loads modules and starts `dvb_server` and `init_client` in the
background; it then waits for `/dev/fb0`. Device initialization is not proof
that a process drew to the screen or released it, and the behavior of those
components remains unverified. Disabling S65 blindly could also prevent
graphics device initialization.

The inspected build metadata at OpenPLi revision
`2875f36520013385b0e2be522e6405d89daacd03` selects the Vu+ platform utility
for this machine with `dvbproxy`, registers it at S65, and identifies the
closed vendor archive `platform-util-vuduo4kse-17.1-20210527.r0.tar.gz`
(SHA-256 `18f22cb956f5cdf751a435a2580aab075e0bac65b2465a802f1a480e3b77be7f`).
The generic build-source script launches `dvb_server` and `init_client` in
the background and waits without a timeout for `/dev/fb0` to become a character
device. That test does not wait for either process to exit or establish
display readiness. If the device never appears, this S65 loop can prevent
later boot scripts and runlevel services from being reached.

Static inspection of the checksum-verified archive found NEXUS display and
graphics settings names in `dvb_server`, and `NEXUS_SurfaceClient_Acquire`,
`NxClient_GetDisplaySettings` and `NxClient_SetDisplaySettings` in
`init_client`. These strings show potential interfaces, not which code runs,
whether a surface is acquired, or whether pixels are displayed. The operator's
read-only snapshot reports that the installed files for both binaries match
the archive and both process names were active. The installed S65 script did
not match the SHA-256 of the generic script in the Windows checkout. A later
read-only comparison showed that the installed script's original bytes match
the generic script committed at the inspected revision (SHA-256
`17e9c2fdf1632fb764ba225f0a9d60174e12444f1dc7ecd440265552357d2a99`).
The checkout had CRLF endings while the committed and installed files have LF
endings; this explains the earlier hash mismatch. The source of the installed
package and its exact build selection are not established by matching content.
The installed script itself waits for `/dev/fb0` without a timeout; its
existence alone does not establish that the background utilities completed
initialization or that the screen is safe for another graphics user.

In the same snapshot both processes held `/dev/nexus` and `/dev/bcm_event`
open; `dvb_server` also held `/dev/input/event0`, and neither showed an open
`/dev/fb0` descriptor. This is a point-in-time descriptor listing, not a
complete account of past or future access, mappings, driver state or resource
ownership. Neither the lack of an open framebuffer descriptor nor the
presence of `/dev/nexus` proves whether they draw, conflict with EGL or
release the hardware. Their role must be understood before altering S65 or
assuming that skipping bootlogo makes a hardware trial safe.

A later read-only `/proc/<pid>/maps` snapshot showed `/dev/nexus` mapped by
both `dvb_server` and `init_client`. A name-filtered search of the same
processes and the running Enigma2 found no mapped library names matching
NEXUS, NxClient, Vupl, VUGLES, EGL, GLES, BCM or BRCM; the filter is not a
complete library inventory and says nothing about statically linked code,
indirect access or other moments. In particular, `/dev/nexus` is a mapped
device in this observation, not an identified shared library. The process
snapshot is from normal operation, not an EGL trial.

The experimental Vupl provider calls Vu+ platform initialization, display
registration and native-window creation; the separate NXPL provider calls
`NxClient_Join` and NXPL registration. These source-level calls and the
vendor binary strings establish relevant interfaces to investigate, not a
proven dependency, conflict or safe coexistence with the running S65
processes. No process was stopped, and no display transition was tested.

Static inspection of the checksum-verified Duo 4K SE `libvupl` archive
(`libvupl-0.1.0-vuduo4kse-20200319.r1.tar.gz`, SHA-256
`b0d117cd5edbc0316984da45c0c0950cd31d3338e46105cf70ec3e243565d2cb`)
and the platform utility archive above gives a more specific connection.
Their 32-bit ELF dynamic tables list `libdvb_base.so` for all three binaries
and `libdvb_client.so` for both `libvupl.so` and `init_client`. Both latter
files also have an undefined dynamic `NxClient_Join` symbol; `dvb_server`
has undefined dynamic `NEXUS_Display_Open` and `NEXUS_Display_SetSettings`
symbols. These are load-time dependency declarations and symbol references,
not proof that a particular function runs, how symbols resolve in the
receiver, or which process owns or safely releases the screen. The libraries
listed here were not identified by the earlier name-filtered maps search,
which did not include `libdvb` in its filter.

A subsequent read-only receiver snapshot during normal operation found
`/usr/lib/libdvb_base.so` mapped by `dvb_server`, `init_client` and
Enigma2, and `/usr/lib/libdvb_client.so` mapped by `init_client` and
Enigma2. This confirms those mappings at the time of observation, not that
the processes call particular functions, use the same library instance or
data, or coexist safely with an EGL client. The path names alone do not
establish the libraries' contents or prove how any symbol resolves. No EGL
trial or display transition was performed.

The build metadata at revision `2875f36520013385b0e2be522e6405d89daacd03`
selects `libgles-vuduo4kse-17.1-20210527.r0.tar.gz` (SHA-256
`b20224f50c25ac4c6710b3de490667143017ca3306c7d13d4fa476113feff1e9`).
The archive checksum was verified before hashing its two library files. A
later read-only receiver check found the same SHA-256 values for the files
currently at the mapped path names:

| Library | SHA-256 |
| --- | --- |
| `libdvb_base.so` | `1ec428ad85c240dc0c91a4fb1d376f20c12f2c3bfd3e54013b58b08c7e4a37c8` |
| `libdvb_client.so` | `1f504e429eddb4a44e925693cee557600afae9aa70e73d0462ca05fe66cbdca3` |

This identifies the bytes currently on disk with those in that archive; it
does not establish the installed package's provenance or version metadata,
prove that the mappings still refer to those same file instances, or establish
runtime behavior or safe EGL coexistence.

Further static inspection of those verified archives found that
`libdvb_client.so` defines the dynamic symbols `NxClient_Join`,
`NxClient_Uninit`, `NxClient_GetDisplaySettings` and
`NxClient_SetDisplaySettings`. `libdvb_base.so` defines
`NEXUS_SurfaceClient_Acquire`, `NEXUS_Display_Open` and the display-setting
symbols referenced above. These definitions are compatible symbol-name
candidates for the previously observed undefined references; they do not
prove which definitions a receiver's dynamic linker actually selects or
that any of the functions executes.

The examined `libvupl.so` also has an undefined
`NXPL_RegisterNexusDisplayPlatform` symbol, defined by the archive's
`libnxpl.so`, but does not itself list `libnxpl.so` as a `DT_NEEDED`
dependency. The experimental configure logic adds `-lnxpl` when constructing
its default `VUPL_LIBS` and checks whether a small program links; an explicit
`VUPL_LIBS` override must supply the required libraries itself. This static
comparison does not establish that the receiver has these exact `libvupl` or
`libnxpl` files, nor does the link check establish target runtime behavior,
display ownership or recovery.

A later read-only check found `/usr/lib/libnxpl.so` on the receiver with
SHA-256 `a559e2012dd9170b12cac6316ae45c3f134f3cefa094a0ab4382f9fa90cf30f8`,
matching the corresponding file in the verified `libgles` archive above.
`/usr/lib/libvupl.so` was absent at the time of this check; the
checksum-verified `libvupl` archive's library has SHA-256
`f2a73e96fb508a75711b47c9d69f3429e165bbb83c25eff53cd4d149e70a1af1`.
The check covered those exact paths only: it did not inventory other library
locations, prove which libraries a loader would select, or establish that a
provider can be built or used safely on the receiver. Nothing was installed.

The inspected build metadata also contains a separate Qt EGLFS path that needs
to be considered as a possible display user. At revision
`2875f36520013385b0e2be522e6405d89daacd03`, the
[Duo 4K SE machine configuration](https://github.com/norhap/openpli-oe-core/blob/2875f36520013385b0e2be522e6405d89daacd03/meta-vuplus/conf/machine/vuduo4kse.conf)
includes `vu-eglfs`. The
[Qt bbappend](https://github.com/norhap/openpli-oe-core/blob/2875f36520013385b0e2be522e6405d89daacd03/meta-openpli/recipes-qt/qt5/qtbase_git.bbappend)
conditionally adds a
[libvupl EGLFS integration patch](https://github.com/norhap/openpli-oe-core/blob/2875f36520013385b0e2be522e6405d89daacd03/meta-openpli/recipes-qt/qt5/qtbase-git/0001-Add-eglfs-libvupl-support-for-INTEGRITY.patch)
and dependencies. The patch initializes and registers the Vu+ platform,
creates a native window and includes destruction and termination calls.
A separate [HbbTV plugin patch](https://github.com/norhap/openpli-oe-core/blob/2875f36520013385b0e2be522e6405d89daacd03/meta-openpli/recipes-qt/openhbbtvbrowser/enigma2-plugin-extensions-openhbbtvbrowser/0001-add-vuplus-support.patch)
constructs a browser command with an EGLFS size for Vu+. These are build
and source paths, not evidence that the packages are installed, that this
integration is selected or running, or that its teardown releases the display.

The Qt bbappend assigns `SET_QT_QPA_EGLFS_INTEGRATION` several times with
`=`; the final assignment tests `gb-eglfs` rather than `vu-eglfs`. Its
conditional `DEPENDS:append` and `RDEPENDS:${PN}:append` also lack a leading
separator. An isolated Ubuntu CI run against that exact build revision and
`MACHINE=vuduo4kse` confirmed that ordinary `bitbake -e qtbase` fails:
BitBake cannot find a provider for the concatenated name `zstdlibvupl`, and
cannot find a build or runtime provider named `libgles` for this machine.
These are metadata-resolution failures, not a Qt compile or receiver test.

The [diagnostic CI run](https://github.com/norhap/enigma2/actions/runs/50367045637)
then temporarily marked those two build names as assumed and removed
`libgles` from Qt's runtime dependencies **in its disposable configuration
only**. Under that altered configuration the expanded Qt metadata still
contains `zstdlibvupl libgles`, selects the Vu+ EGLFS patch and shows
`SET_QT_QPA_EGLFS_INTEGRATION=""`. Its displayed `RDEPENDS` is deliberately
modified and must not be treated as the original value. A green diagnostic
job means those observations were obtained; it does not mean Qt dependencies
were fixed or the image built. A direct `bitbake -e -b` inspection in this
setup did not include the expected append and was not used for these results.
Actual plugin selection and receiver behavior remain unverified. No build
metadata or receiver files were changed by that diagnostic.

An isolated build-repository branch, `egl-qt-metadata-456575cb`, corrects
the dependency names and the Vu+ Qt EGLFS integration selection. Its
[BitBake CI](https://github.com/norhap/openpli-oe-core/actions/runs/50369032848)
resolved `qtbase` without artificial providers for Duo 4K SE and Ultimo 4K,
and checked Duo 4K SE with `vu-eglfs` removed. This is not a Qt compile,
image build, merge into the normal build branch or receiver test.

The checksum-verified vendor cube example
(`libvupl-example-cube-0.2.1.r1.tar.gz`, SHA-256
`eeda739794d85a79e0beaafd836136367ff50d85a7adf8bba5b40874c3377c9f`)
is not a reliable recovery test. Its Vu+ path calls platform initialization,
registration and native-window creation before EGL setup. It also contains
an EGL and platform cleanup sequence, but its Vu+ event-loop condition always
returns false, so normal execution does not reach that sequence. Moreover,
the example zeroes its context and calls platform initialization before
assigning the requested window dimensions to it; this passes zero dimensions
for this invocation, unlike the experimental provider's positive dimensions.
The effect of those arguments inside the closed library is unknown. The
example's sequence must not be copied as evidence of correct dimensions,
graceful shutdown or framebuffer recovery. No example was run on hardware.

For a future integrated design, the boot path must fail closed before its
display-affecting actions as well as before the GUI, including when the guard
or its persistent storage is missing, invalid or busy. Every other display
entry point must be accounted for; an advisory lock cannot constrain
non-cooperating programs. The current wrapper cannot simply wrap each boot
action independently: it arms the latch for every command and has no way to
clear it, so even a normal bootlogo would block the following GUI.
Recovery requires a non-graphical management path and independent evidence
that all relevant users have stopped and the hardware has released the display.
Until such evidence and a durable recovery transition are defined and tested,
an armed or uncertain state must remain blocked; neither process exit nor reboot
alone is treated here as proof of hardware recovery.
The intended policy preserves the initial bootlogo when startup is independently
known safe, but blocks display-affecting actions, including a later bootlogo,
after an unconfirmed release until external recovery. The existing
`OMIT_BOOTLOGO` prototype does not implement that policy.
Test-only boot checks show that holding the guard and requiring READY before
simulated console, video and bootlogo actions blocks them when the guard is
armed, invalid, missing or busy. However, another simulation shows why this is
not yet a safe handoff: a boot command can fork a responsive child and exit;
after the check releases its lock, the experimental EGL wrapper can arm the
guard and start while that child is still active. These tests do not execute
S65 or S70, establish physical display ownership, or implement a boot gate.
Another test-only boot model explicitly selects a trial policy that skips the
simulated S70 display actions but retains simulated S65, checks the policy
prototype and then starts the GUI through the existing wrapper. An armed,
missing, invalid or busy guard blocks the simulated GUI, including on a second
trial-policy boot. A missing policy tool or unexpected decision also blocks it.
A separately
selected normal policy retains the simulated bootlogo and GUI. The test supplies
the policy on each run: it does not implement or prove trustworthy policy
selection across reboot, execute the real scripts, or establish that S65 and
other display users are safe.
A negative selection simulation shows that if disappearance of a trial marker
selects an unguarded normal path, simulated boot graphics and GUI can start
despite the guard remaining ARMED. In the same model, a separately fixed
experimental selection blocks graphics with an armed or missing guard even
when the marker is absent. This does not implement that fixed selection or
prove that it survives reboot, updates or restoration of an older image.
For a future experimental image, a candidate fixed selection must cover both
independent boot entries, without selecting normal mode when a marker is lost:

* The S70 bootlogo entry itself must check the experimental policy before any
  console, video or bootlogo action. A missing helper or failed check must not
  invoke the original bootlogo as a fallback.
* The init entry for every GUI respawn must invoke the protected experimental
  startup, not the unguarded launcher. It must not fall back if that entry or
  its helpers are unavailable. A failed S70 check must also prevent the GUI
  entry from starting graphics for that boot; a per-boot success indication
  would need to be initialized, bound to the current boot and checked safely.
* Package installation and updates would have to preserve both entries and
  their dependencies together, while a separately built normal image retains
  its existing behavior. An armed, absent, invalid or uncertain guard must not
  be automatically recreated as READY during installation, update or recovery.

The inspected build source supplies an `inittab` that respawns
`/usr/bin/enigma2.sh`, and the separately supplied Vu+ bootlogo recipe registers
S70. The operator's read-only output from the Vu+ also shows that respawn entry:
its `/etc/init.d/rcS` executes `/etc/init.d/rc S`, whose startup loop does not
explicitly check each script's exit status before continuing. The runner sources
`/etc/default/rcS`; selected settings were subsequently reported above, but
its full contents were not inspected. A failing S70 alone is
therefore not a demonstrated barrier to a later GUI respawn; the GUI entry must
independently enforce the per-boot outcome. A test-only model supplies boot IDs
and lets a simulated S70 record success only after the actual policy prototype
returns `OMIT_BOOTLOGO`. Its separate simulated GUI entry refuses missing,
pending or previous-boot confirmation before invoking the experimental startup.
The test also keeps the GUI blocked after an S70 policy failure even when a
later policy check succeeds, and rejects another S70 attempt in that boot; after
a valid confirmation on a different boot, the existing guard still blocks a
second GUI. A separate negative process test pauses a simulated GUI entry
after it reads a valid confirmation; a simulated repeated S70 attempt then
sets it to pending. A fresh entry is blocked, but the paused entry continues
through the actual experimental startup and launches its simulated GUI.
The existing guard does not recheck that confirmation, so the sequential model
does not protect this check-to-start race. Another test-only model puts both
confirmation access and guard arming under the same advisory guard lock. A
cooperating S70 attempt cannot change the confirmation while the GUI entry holds
the lock; if it changes the confirmation first, the GUI is blocked. This model
does not use the actual experimental startup or wrapper: those acquire the
guard themselves and cannot simply be called while it is already held.
It also exposes an unresolved failure: an S70 attempt rejected because the
lock is busy cannot record its failure, and the already checked GUI proceeds.
A later attempt can invalidate the confirmation after the simulated GUI exits;
the model does not test how an active GUI would be stopped. Thus this locking
experiment alone does not satisfy the proposed fail-closed requirement. The
boot IDs and confirmation file are test fixtures,
not a safe implementation: identity, storage, permissions, atomicity, ordering
and concurrent or interrupted checks are not established. This candidate does
not yet define a safe update transaction or per-boot indication.
The verified Vu+ kernel source provides `/proc/sys/kernel/random/boot_id`:
`linux/kernel/sysctl.c` registers the random sysctls and
`linux/drivers/char/random.c` lazily generates and retains a UUID for that
kernel instance. The separately inspected build defconfig enables `CONFIG_SYSCTL`,
`CONFIG_PROC_FS` and `CONFIG_PROC_SYSCTL`, but does not establish the running
configuration. On the receiver, the operator reported two successful reads with
valid UUID format and identical values, without sharing the identifier. This
is evidence for the current boot only: early-boot availability, change across
reboots, uniqueness, trustworthy storage and behavior after restoring images
have not been verified. A boot ID can help reject stale confirmation; it does
not serialize a check with launch, preserve an S70 failure, authenticate state,
or resolve the races and surviving graphics processes described here.
A separate test-only coordinator orders simulated S70 and GUI requests over a
local socket. A failure processed before authorization blocks the GUI; a
failure processed afterward blocks another request but the first simulated GUI
still responds. The test arms the actual guard before spawning the simulated
GUI and keeps its lock while the coordinator lives. It also checks loss of the
channel before authorization, loss of a reply after requesting startup, and
coordinator death with a surviving GUI. A restarted coordinator starts pending
and cannot start another GUI through the still-armed guard. Requests and boot
success are supplied by the test, not the actual S70 or SysV; messages can be
lost before the coordinator observes them. This is not a production protocol,
does not prove timely fault delivery or stopping a surviving GUI, and does not
establish physical display recovery. A further two-channel simulation tests a
nonblocking check for pending S70 faults immediately before GUI startup. A
fault queued before that check is processed and blocks startup, but a fault
queued after the check can remain unacknowledged until after the simulated GUI
starts. The coordinator then blocks a further request while the first GUI
continues responding. These controlled interleavings do not test real S70 or
prove that a final channel check closes the race.
A separate test represents a post-approval fault by sending the existing
manual cancellation signal to the actual trial supervisor under the guard
wrapper. The direct simulated GUI stops, including when it ignores SIGTERM and
the supervisor escalates to SIGKILL, but its simulated display descendant
continues responding. The guard stays armed and blocks another wrapped start.
The test does not connect S70 or the coordinator to cancellation, stop all
descendants, prove hardware release or enable automatic framebuffer recovery.
A further process test runs the real guard wrapper in an isolated session and
sends SIGTERM to its verified test process group. A cooperating simulated
descendant remaining in that group receives the signal and exits; another
descendant first creates a new session and continues responding afterward.
The guard stays armed and blocks another wrapped start in both cases. This
does not establish that real display processes remain in a group, that signals
stop all users, or that hardware resources have been released.
The operator's read-only Vu+ Duo 4K SE snapshot reports kernel `4.1.45-1.17`,
lists `cgroup` but not `cgroup2` in `/proc/filesystems`, and shows no controller
rows in `/proc/cgroups`, no cgroup mounts in `/proc/self/mountinfo`, and an
empty `/proc/1/cgroup`. The queried cgroup v2 files were absent, and the running
kernel configuration was unavailable through the checked paths. The separately
inspected build-source defconfig enables `CONFIG_CGROUPS` but disables
`CONFIG_CGROUP_FREEZER`; it does not prove the running configuration. This
snapshot does not provide an existing cgroup containment mechanism for the
trial. It does not rule out other kernel capabilities or a separately designed
configuration, and no cgroup was mounted, created or tested on the receiver.

The Duo 4K SE build recipe points to the Vu+ `stblinux-4.1-1.17` source
[archive](https://downloads.openpli.org/archive/vuplus/stblinux-4.1-1.17.tar.bz2)
(SHA-256 `18ecc79522f6b975c96cca7975eb31db93d2e8cfea6755451bba0a1a28feb0bd`).
Inspection of that verified archive gives the following source-level evidence,
not proof that the installed kernel was built from it or behaves identically:

- `linux/kernel/cgroup.c` (`parse_cgroupfs_options` and `cgroup_mount`) accepts
  an explicitly empty, named legacy hierarchy: `none` selects no controllers
  and `name=` supplies the required name. Thus an empty `/proc/cgroups` does
  not by itself rule out such a hierarchy. Successful mounting on the receiver
  and its operational prerequisites remain untested.
- `linux/Documentation/cgroups/cgroups.txt` sections 1.3 and 2.2 describe
  inherited membership at fork and migration using `tasks` or `cgroup.procs`;
  `linux/kernel/fork.c` and `cgroup_post_fork` in `cgroup.c` implement the fork
  integration. Starting a launcher inside the group before it creates graphics
  descendants could track descendants that call `setsid()`, provided they
  remain in that cgroup. Group membership is distinct from a process group.
- The same documentation and `__cgroup_procs_write` in `cgroup.c` show that
  migration is possible with appropriate filesystem and task permissions. A
  privileged participant able to write to another cgroup can move out;
  membership alone is not a security boundary. Attaching an already running
  process is also not a substitute for placing it before descendants start.
- The legacy core files listed in `cgroup_legacy_base_files` include `tasks`,
  `cgroup.procs`, `notify_on_release` and `release_agent`, but no atomic
  `cgroup.kill` operation. Enumerating PIDs and signalling them separately
  requires its own race-safe design, including concurrent forks, PID reuse,
  possible child cgroups and migration. A release notification can follow
  migration as well as exit and is not proof that graphics users died.
- The inspected build defconfig disables `CONFIG_CGROUP_FREEZER`, while
  `linux/init/Kconfig` describes it as a separate controller for freezing
  tasks. Neither that source defconfig nor the source alone establishes the
  installed configuration. A freezer, even if available, would not by itself
  prove process termination or release of display hardware.

Therefore a named hierarchy is worth investigating as process accounting, not
yet as a complete containment or recovery solution. Any future experiment must
first establish target support and permissions, handle launch and cleanup races,
and protect all graphics entry points. It must not automatically disarm the
guard or restart framebuffer merely because the group appears empty.
An additional test models membership in memory, using real harmless subprocesses
but no cgroup mount. It takes a cleanup snapshot before adding a modeled late
member, or after removing a modeled migrated process. It checks that signaling
only the snapshot leaves a responding process, even when modeled membership is
empty, and that the actual armed guard blocks a wrapped retry. The processes
are independent test children: fork inheritance, cgroup migration, kernel
enumeration and PID reuse are not exercised. This controlled model demonstrates
neither a kernel behavior test nor a safe cleanup algorithm.
Another test models PID reuse with a synthetic process registry and a mocked
signal operation: an unchanged identity reaches the intended target, and a
replacement after the original exits and is reaped but before the identity
check is rejected. If replacement instead
occurs after the check but before the simulated signal, the signal reaches the
unrelated replacement. The actual guard stays armed and blocks wrapped retries
in all three cases. No operating-system PID is reused or signaled by that
model; it shows the check-to-signal race, not a measured kernel occurrence or
a safe method for signaling processes.

The verified Vu+ kernel source provides `PR_SET_CHILD_SUBREAPER` in
`linux/kernel/sys.c` and reparenting to a living ancestor subreaper in
`linux/kernel/exit.c`; `linux/kernel/fork.c` propagates the ancestor indication
to newly created descendants. The subreaper must be established before
launching descendants. The setting itself is not inherited as a subreaper
attribute ([manual](https://man7.org/linux/man-pages/man2/PR_SET_CHILD_SUBREAPER.2const.html)).
A Linux test starts a separate subreaper, creates an intermediate process and
a descendant that calls `setsid()`, then lets the intermediate exit. The
descendant remains alive, reports that the subreaper adopted it, and exits
cooperatively before the subreaper reaps it. This is a test of the CI host
kernel, not the receiver or the actual trial supervisor. Adoption does not
automatically stop descendants, discover every graphics user, prevent escape
from a cgroup, solve cleanup races or prove display release. The current trial
supervisor still stops and waits for its direct child only.
Another Linux test runs a test-only subreaper under the actual guard wrapper.
After a `setsid()` descendant is adopted, the test asks the subreaper to kill
itself with SIGKILL. The descendant reports a different parent and continues
responding, while the actual guard remains armed and blocks a wrapped retry.
The descendant is then stopped cooperatively. This does not modify the real
trial supervisor or establish safety on the receiver.

The verified Vu+ source also contains `PR_SET_PDEATHSIG` in `linux/kernel/sys.c`;
`linux/kernel/fork.c` clears the setting in newly forked children. A Linux test
uses a cooperative, `setsid()` child of a test-only parent under the guard
wrapper. When the child installs a SIGTERM parent-death handler before the
parent is killed, it receives the signal and exits. When installation is
delayed until after the parent dies, the child sees a different parent, gets
no past signal and remains responsive. The actual guard remains armed and
blocks a wrapped retry in both cases. This tests the CI host, not the receiver,
and does not implement a production watchdog. The
[interface](https://man7.org/linux/man-pages/man2/PR_SET_PDEATHSIG.2const.html)
requires cooperation, is cleared for new forked children and under certain
credential changes, and has thread-parent and signal-handling caveats. A
parent check can help detect an early death but does not stop noncooperating
descendants or prove graphics hardware release.

The source's ARM syscall header does not expose `pidfd_open` or
`pidfd_send_signal`, and a textual search of kernel, include and ARM C/header
sources found no `pidfd` references. These upstream interfaces appeared in Linux
[5.3](https://man7.org/linux/man-pages/man2/pidfd_open.2.html) and
[5.1](https://man7.org/linux/man-pages/man2/pidfd_send_signal.2.html)
respectively. This is source-level evidence, not a runtime test of the
installed kernel or proof about undisclosed vendor changes. Do not rely on
pidfds for this receiver without independently verifying the running kernel.
Replacing
or rolling back the init configuration, boot scripts, selection and guard can
bypass all checks; preventing that requires an independently enforced
mechanism or operational restriction, which has not been established. S65,
other display users, storage identity and non-graphical recovery also remain
unverified. Nothing in this proposal is installed or sufficient to enable EGL.
The existing one-shot request in `/run` must not be used as that safety
policy. A negative simulation uses the actual launcher functions: once they
consume the request, an incorrectly designed bootlogo decision based only on
its presence permits simulated boot graphics, even while the persistent guard
is armed and blocks the next wrapped GUI. This models a second boot decision,
not an actual reboot or the installed boot script. The real launcher also runs
its backdrop block before consuming the request when not in guarded single-pass
mode; this remains a separate display entry point to protect.
An independent prototype, `tools/egl_trial_boot_policy.py <guard-directory>`,
is for simulation only and is not installed. For either valid guard state it
prints `OMIT_BOOTLOGO` and exits 0, without changing the state or consulting
the one-shot request. Missing, invalid or busy guards produce an error and
status 125 without a decision. A future experimental boot entry would have to
be selected independently of the request and fail closed on any error or missing
policy tool; normal boot remains a separate, unchanged path. The output is
never permission to start graphics, and this prototype does not enforce the
decision, establish persistent policy selection or validate receiver storage.
`tools/egl_trial_experimental_start.py` is another non-installed,
simulation-only prototype. It requires the exact `OMIT_BOOTLOGO` decision from
the adjacent policy tool before starting a simulated command through the
adjacent guarded wrapper. A policy error, missing policy or unexpected decision
blocks the command; a missing wrapper also cannot fall back to an unguarded
command. The wrapper rechecks and arms the guard rather than treating the
policy snapshot as permission. Separate process invocations test that an armed
guard remains blocking without the one-shot request. The caller must select this
entry every time; no SysV entry, boot script, update mechanism or receiver is
changed, and persistence or exclusive display ownership is not established.
A process test kills that entry while its wrapper and simulated GUI survive: a
new entry is blocked by the busy guard. After the wrapper is also killed, the
simulated GUI continues responding and another entry is blocked by the armed
state. This does not stop surviving children, exercise real SysV respawn or
prove that a physical display was released.
The wrapper alone
is therefore not a safe integration. The wrapper arms the guard even if the
guarded launcher refuses to start without a prepared trial. The crash leaves
the supervisor's cancellation FIFO behind and, before approval, its approval FIFO
too, so the launcher cannot remove its temporary session directory. The wrapper
is test-only; the actual launcher is not integrated with the persistent guard and the tests do not
exercise SysV or Vu+.
A separate test invokes that wrapper with the launcher's actual backdrop block and
Enigma start function with simulated executables. READY permits the Enigma start
while guarded single-pass mode skips the backdrop.
An armed, invalid, missing or locked guard blocks the launcher before either runs. This
does not execute the full launcher or guard other display users.
Before manual approval, queued child events take priority over approval, even
when heartbeats precede a revocation. A continuous event stream may delay approval
until the original confirmation deadline. Separate channels cannot establish a
strict ordering for events arriving concurrently.
The supervisor also has an experimental, opt-in `--heartbeat-timeout` option;
the normal launcher does not enable it. A child opting in may send event `0x04`
after readiness acknowledgment, including while waiting for manual approval.
Only after confirmation does the monotonic deadline start; each heartbeat
renews it, while readiness events do not. A missing heartbeat stops the child
and returns status 124, including during an announced shutdown. The sender
must keep heartbeats timely until clean-close and account for queued events;
after clean-close no further events are allowed and the deadline still applies.
The experimental channel can send a heartbeat after acknowledgement; calls
must be serialized with the render observers and channel closure. X11 tests
send heartbeats from a test main-loop timer, both through an orderly stop and
through a simulated main-loop stall followed by a simulated framebuffer start.
An experimental nonblocking render-progress probe holds at most one queued
callback, reports queue contention and reports each completion only once.
The render controller must remain alive while polling; a queued callback keeps
its own state even if the probe is destroyed. X11 test-only scenarios send a
heartbeat after each completion and cover a responsive renderer and a blocked
render thread while the main loop continues; timeout leads to a simulated
framebuffer start. The probe is not connected to the main renderer. A completed
probe may already be stale when observed and does not prove a frame was drawn.
Additional X11 tests fill the graphics queue to capacity while the test main
loop remains active. They check that a brief blockage resumes heartbeats and
that a persistent blockage reaches the supervisor's deadline and simulated
framebuffer start. The timings are solely test fixtures.
The tests use test-only intervals; none is recommended for the receiver. A
heartbeat or completed probe demonstrates only the progress it observes, not
display visibility, physical recovery or system health. The heartbeat
is not connected to the main renderer or enabled by the normal launcher.
The caller must stop the trial even if
sending an event fails. The main
renderer sends readiness only in the experimental entry, which does not consume
the supervisor's approval or enable teletext.
Neither readiness nor approval proves that the screen can be recovered. An
eventual SSH approval must only be sent after the operator has checked the
actual display. Launcher tests simulate unapproved, revoked, post-approval fatal
and status-125 trials followed by a normal framebuffer start; they do not prove
physical display recovery. One X11 integration test combines the launcher,
supervisor and blocked-cleanup trial before a simulated framebuffer start.
Another injects a presentation failure into the X11 trial while the child
ignores SIGTERM; the supervisor reports escalation to SIGKILL before the
simulated framebuffer start. An additional scenario blocks the main thread
before the render thread reports a presentation failure through both the local
signal and supervisor channel. The supervisor still forces termination and
the launcher starts simulated framebuffer; the local signal is not consumed.
These are not hardware recovery tests, and a failure before the render thread
can report it is not detected by this scenario.

## First-boot front-panel progress

When no previous startup profile is available, the front-panel progress
advances at known Enigma2 startup stages. These percentages represent stages,
not elapsed-time estimates. The first boot records real checkpoint timings
in `/var/local/profile`; subsequent starts use those timings as before.

## Optional libsoup HTTP/1.1 workaround

The "Force HTTP/1.1 for libsoup" option is enabled by default to work around
excessive memory use on affected HTTP/2 streams. It can be changed in
Customize (Expert mode); restart the GUI to apply changes.

When enabled, the launcher sets `SOUP_FORCE_HTTP1=1` before starting Enigma2.
It affects all libsoup connections in the process, including live IPTV and
VOD, not just movie playback. It does not change TLS certificate settings
or enable profiling. Disable it and restart the GUI to restore normal
protocol negotiation if a service is incompatible.

An explicitly supplied `SOUP_FORCE_HTTP1` environment variable is still
respected when the option is disabled; remove that external override too
to restore normal negotiation. In libsoup, even a value of `0` enables the
override because the variable's presence is what matters.

## Reloading satellites

When a client such as OpenWebif requests a transponder reload, Enigma2 also
refreshes satellite choices and creates configuration entries for new
satellites without a GUI restart. Copying an XML file alone does not trigger
the reload. Configure new satellites and save the tuner settings to apply the
antenna configuration; a reload does not automatically reconfigure tuners.
