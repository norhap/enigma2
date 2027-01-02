## Enigma2 ##
[![License: GPL v2](https://img.shields.io/badge/License-GPL%20v2-blue.svg)](https://www.gnu.org/licenses/old-licenses/gpl-2.0.en.html)
## To build Enigma2:
 https://wiki.openpli.org/Information_for_Developers

## Experimental GLES shaders

`E2EGL_DIRECT=1` selects an experimental Vu+ EGL session when experimental
main EGL is compiled. This is the only EGL mode the launcher supports.
It preserves normal launcher exit codes after attempting render-thread and
NXPL cleanup; returned cleanup calls do not prove physical display release.
The normal framebuffer remains the default.
Detected fatal graphics failures terminate the process with status 125.

Receiver status, reported by the user on 2026-12-25 for a Vu+ Duo 4K SE image
that includes the window fade: with only the direct mode enabled, and none of
the optional GPU fill, texture scene or blending variables below, the fade
works, the earlier slowdown is gone and the earlier crash has not recurred.
Text offset lifetime was fixed and the blending variables were removed in the
same period, so the cause of that crash is not established. No timings were
measured. The user had previously reported that direct mode boots, restarts and
exits teletext successfully.

The earlier supervised trial (`egl_trial_*.py`, its launcher hooks, persistent
guard and tests) has been removed. The C++ supervised entry is still compiled
and tested as described below, but nothing in this repository starts it. The
removed tools and their design notes remain in the history up to `daa270e6a`.

When explicitly enabled with `E2EGL_GPU_FILL=1`, solid fills and clears use
GLES. With `E2EGL_TEXTURE_SCENE=1` they are drawn into the retained scene
described below; otherwise the changed pixels are read back into the CPU pixmap
immediately, which may be slow. A failed GLES fill is logged and disables this
path in favor of CPU drawing.
In direct mode, showing or hiding a window cross-fades the whole screen from
the previous frame to the new one for about 200 ms. Set `E2EGL_WINDOW_FADE=0`
to disable it. It needs none of the options below. The previous frame is
uploaded only when a window changes and is released after the fade; other
presentations are unchanged. While a retained batch is pending, both frames are
copies of the retained scene instead, with no upload or readback. The fade ends
with the exact new frame. It blocks
the render thread while it runs. If it fails, it is logged once and disabled,
and presentation continues without it. Dialogs that turn animation off, such as
volume and picture-in-picture, do not fade. The normal framebuffer does not use
this path.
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
Each new batch uploads the whole surface, so letting blended blits start
batches multiplied those transfers.
This reduces them by construction; the effect on the receiver has not been measured.
Alternatively, `E2EGL_STANDARD_BLEND=1` enables experimental standard GLES
alpha blending for eligible unscaled blits, similar to openATV. It avoids the
per-blit destination snapshot but can differ from software blending by pixel
values. Small 32-bit source textures for standard-blend and non-blended scene
blits use a bounded, content-checked cache to
avoid repeated uploads. It is off by default and cannot be combined with `E2EGL_EXACT_BLEND=1`.
It still requires `E2EGL_TEXTURE_SCENE=1` and has not been validated on the
receiver. Neither option changes the framebuffer renderer.
Texture blits are drawn to a retained GLES scene. Changed regions are read back to
the CPU surface lazily: a retained frame presentation keeps them on the GPU.
Software drawing with a known area stays in the batch. Only the pending pixels
inside its clip are read back, and none for fills and clears, which replace
them; that area is uploaded to the scene again before the next GLES draw or
presentation. The whole batch is still synchronized before a render-thread
callback, external access, the spinner, drawing that may read outside its clip,
the EGL fallback presenter, resize or
shutdown. Nearby dirty rectangles can share one readback when the
extra area is at most 25% of the dirty bytes and 1 MiB; only dirty pixels are
copied into the CPU surface. State-only commands can run between texture blits without
ending the batch. Window notifications also leave the
batch pending. Other blits and drawing continue on the CPU. The scene
starts each batch from the CPU surface, except when an unblended, unmasked
full-screen blit overwrites an existing scene; it is not yet a full GPU renderer
and may not improve performance. When its dimensions are unchanged, the scene
texture and framebuffer are reused for the next full CPU upload. This option is disabled by default. Direct
access to pixmap memory is not intercepted; callers must serialize CPU access
with the render thread, and pixels written that way while a batch is pending are
not presented. Compatibility with all external plugins is unverified.
For diagnostics, `E2EGL_TRAFFIC_STATS=1` logs transfer counters at the next flush
after at least five seconds. Each report covers the activity since the previous
report, including texture and glyph-atlas uploads, scene readbacks and GPU copies.
A second line counts what the CPU drew while a batch was pending, by kind and
area: fills, blended, scaled, rounded and other blits, rectangles, lines and
text, plus readbacks of the whole batch.
The first interval also includes startup traffic; idle periods are reported at the
next flush. These are logical payload estimates, not measured physical bandwidth
or GPU stall times, and may not include transfers performed by drivers or plugins.
GLES builds install the Animation Setup plugin.
The experimental selection motion follows its listbox setting:
disabled by default, enabled explicitly, or enabled when the current window animation
is active. Its speed follows the configured animation speed. It requires the retained
texture scene described above. It redraws the full frame and conservatively keeps
foreground windows and overlapping widgets unchanged; the bar does not move through
them. The exception is the frontmost translucent modal window, which is blended over the
bar when the bar itself is opaque. Two- and three-colour bar gradients follow the software
gradient's pixel positions. A selection pixmap or an opaque gradient moves with the bar:
only row pixels that differ from the selected background are kept above it. Where that background is not known, for example below transparent
pixmap areas of a transparent list, the row is copied unchanged. Pixmaps that are
neither 32-bit nor 8-bit with a palette keep the non-animated selection. Selection
frames run between render-queue operations;
repeated moves in the same list can retarget the bar without waiting for the
previous motion. Unrelated drawing cancels the motion and presents the next
complete frame. Window fades still use their existing synchronous presentation.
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
unconfirmed. Returning from the NXPL
calls is not evidence that the hardware is available to framebuffer. The user's
direct-mode image enables these three variables.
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
environment flag alone provides no protection against restarts or other
graphics users. A Linux build with a
mock NXPL library and isolated X11 tests cover the selected, failed and
cleanup-pending helper paths; they do not exercise actual Vu+ NXPL or physical
hardware. Do not enable this experiment on a receiver.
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
The experimental EGL DC can use the trial channel to authorize
teletext only after presenting a frame, receiving that event, and configuring a
fatal-error observer. The caller must serialize channel access and arrange its
own fail-safe stop on fatal notification. A failed suspension, framebuffer lock,
restoration or restart then notifies that observer.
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
manual approval. An X11 test paints and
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

## Changing the skin without restarting the GUI

Skin Selection offers to apply the selected skin immediately when it uses the
same resolution as the current one. The InfoBar, channel list, volume bar and
the other permanent windows are rebuilt with the new skin; the current service
and recordings are not interrupted. The approach follows openATV's.

Restarting the GUI is still required for a skin with another resolution, for
display (LCD) skins, while picture in picture is active, or when Skin Selection
is opened from anything other than the InfoBar or its menus. If applying the
skin fails, the GUI is restarted with the saved selection.

Plugins which keep a window open permanently are rebuilt too. They can override
`Screen.skinChanged()` when they need to update something else.

## Reloading satellites

When a client such as OpenWebif requests a transponder reload, Enigma2 also
refreshes satellite choices and creates configuration entries for new
satellites without a GUI restart. Copying an XML file alone does not trigger
the reload. Configure new satellites and save the tuner settings to apply the
antenna configuration; a reload does not automatically reconfigure tuners.
