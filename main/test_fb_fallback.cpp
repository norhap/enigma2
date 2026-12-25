#include <lib/gdi/egl/gframebuffer_copy.h>

#include <cassert>
#include <cstdint>
#include <vector>

#ifdef NDEBUG
#error "Framebuffer fallback tests require assertions"
#endif

void testFramebufferFallback()
{
	uint32_t input[] = {0xff010203, 0x80405060, 99, 0xffabcdef, 0, 99};
	std::vector<uint32_t> memory(16, 0xdeadbeef);
	gUnmanagedSurface source(2, 2, 32);
	source.data = input;
	source.stride = 12;
	gUnmanagedSurface first(2, 2, 32);
	first.data = memory.data();
	first.stride = 16;
	gUnmanagedSurface second(first);
	second.data = memory.data() + 8;

	assert(copyFramebufferPages(source, first, &second, memory.data(), memory.size() * sizeof(uint32_t)));
	for (int offset : {0, 8}) {
		assert(memory[offset] == input[0] && memory[offset + 1] == input[1]);
		assert(memory[offset + 4] == input[3] && memory[offset + 5] == input[4]);
		assert(memory[offset + 2] == 0xdeadbeef && memory[offset + 3] == 0xdeadbeef);
		assert(memory[offset + 6] == 0xdeadbeef && memory[offset + 7] == 0xdeadbeef);
	}
	const std::vector<uint32_t> before = memory;
	source.stride = 4;
	assert(!copyFramebufferPages(source, first, &second, memory.data(), memory.size() * sizeof(uint32_t)));
	source.stride = 12;
	second.bpp = 16;
	assert(!copyFramebufferPages(source, first, &second, memory.data(), memory.size() * sizeof(uint32_t)));
	second.bpp = 32;
	second.x = 1;
	assert(!copyFramebufferPages(source, first, &second, memory.data(), memory.size() * sizeof(uint32_t)));
	second.x = 2;
	assert(!copyFramebufferPages(source, first, &second, memory.data(), 52));
	second.data = memory.data() + 4;
	assert(!copyFramebufferPages(source, first, &second, memory.data(), memory.size() * sizeof(uint32_t)));
	second.data = memory.data() + 8;
	source.data = memory.data();
	assert(!copyFramebufferPages(source, first, &second, memory.data(), memory.size() * sizeof(uint32_t)));
	source.data = input;
	source.data_phys = 1;
	assert(!copyFramebufferPages(source, first, &second, memory.data(), memory.size() * sizeof(uint32_t)));
	source.data_phys = 0;
	assert(memory == before);

	input[0] = 0xff112233;
	assert(copyFramebufferPages(source, first, nullptr, memory.data(), memory.size() * sizeof(uint32_t)));
	assert(memory[0] == 0xff112233 && memory[8] == before[8]);
}
