#pragma once

#include "../texture.hpp"
#include <limits>

namespace gli
{
namespace detail
{
	inline size_t packed_image_size(format Format, texture::extent_type Extent, size_t Level)
	{
		const auto BlockExtent = gli::block_extent(Format);
		const auto BlockBytes = gli::block_size(Format);
		const auto LevelExtent = glm::max(Extent >> static_cast<int>(Level), texture::extent_type(1));
		const auto BlockGrid = glm::ceilMultiple(LevelExtent, BlockExtent) / BlockExtent;
		const size_t RowBlocks = static_cast<size_t>(BlockGrid.x) * BlockGrid.y;
		// GLI's storage multiplies the three components of a signed block grid.
		if(RowBlocks > static_cast<size_t>((std::numeric_limits<int>::max)()) / BlockGrid.z ||
			RowBlocks > (std::numeric_limits<size_t>::max)() / BlockBytes / BlockGrid.z)
			return 0;
		return RowBlocks * BlockGrid.z * BlockBytes;
	}
}
}
