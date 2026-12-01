## Enigma2 ##
[![License: GPL v2](https://img.shields.io/badge/License-GPL%20v2-blue.svg)](https://www.gnu.org/licenses/old-licenses/gpl-2.0.en.html)
## To build Enigma2:
 https://wiki.openpli.org/Information_for_Developers

## Optional libsoup HTTP/1.1 workaround

In Customize (Expert mode), enable "Force HTTP/1.1 for libsoup" and accept
the GUI restart to work around excessive memory use on affected HTTP/2
streams. This option is disabled by default (`config.usage.force_http1=False`).

When enabled, the launcher sets `SOUP_FORCE_HTTP1=1` before starting Enigma2.
It affects all libsoup connections in the process, including live IPTV and
VOD, not just movie playback. It does not change TLS certificate settings
or enable profiling. Disable it and restart the GUI to restore normal
protocol negotiation if a service is incompatible.

An explicitly supplied `SOUP_FORCE_HTTP1` environment variable is still
respected when the option is disabled; remove that external override too
to restore normal negotiation. In libsoup, even a value of `0` enables the
override because the variable's presence is what matters.
