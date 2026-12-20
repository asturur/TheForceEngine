#pragma once
#include <TFE_Asset/spriteAsset_Jedi.h>
#include <TFE_Jedi/Renderer/rcommon.h>
#include <cstring>

namespace TFE_Jedi
{
	// Indexed path shared by the desktop atlas and standalone GL textures.
	// WAX compressed offsets are cell-relative. Raw offsets start after the header.
	inline void packIndexedCell(const void* basePtr, const WaxCell* cell, u8* output, s32 stride)
	{
		const auto* bytes = reinterpret_cast<const u8*>(cell);
		const auto* offsets = static_cast<const u8*>(basePtr) + cell->columnOffset;
		u8 columnWorkBuffer[WAX_DECOMPRESS_SIZE];
		for (s32 x = 0; x < cell->sizeX; ++x)
		{
			u32 offset;
			std::memcpy(&offset, offsets + x*sizeof(u32), sizeof(offset));
			const u8* column = bytes + sizeof(WaxCell) + offset;
			if (cell->compressed)
			{
				sprite_decompressColumn(bytes + offset, columnWorkBuffer, cell->sizeY);
				column = columnWorkBuffer;
			}
			for (s32 y = 0; y < cell->sizeY; ++y)
			{
				output[y*stride + x] = column[y];
			}
		}
	}
}
