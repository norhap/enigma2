#pragma once

// The caller owns the socket, prevents inheritance across exec, and stops the trial on failure.
bool sendEGLTrialReadiness(int socketFd, bool ready);
