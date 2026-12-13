#include "../gl.hpp"
#include "file.hpp"
#include "file_texture_layout.hpp"
#include <cstdio>
#include <cstring>

namespace gli{
namespace detail
{
	static unsigned char const FOURCC_KTX10[] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x31, 0x31, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
	static unsigned char const FOURCC_KTX20[] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};

	struct ktx_header10
	{
		std::uint32_t Endianness;
		std::uint32_t GLType;
		std::uint32_t GLTypeSize;
		std::uint32_t GLFormat;
		std::uint32_t GLInternalFormat;
		std::uint32_t GLBaseInternalFormat;
		std::uint32_t PixelWidth;
		std::uint32_t PixelHeight;
		std::uint32_t PixelDepth;
		std::uint32_t NumberOfArrayElements;
		std::uint32_t NumberOfFaces;
		std::uint32_t NumberOfMipmapLevels;
		std::uint32_t BytesOfKeyValueData;
	};

	inline target get_target(ktx_header10 const& Header)
	{
		if(Header.NumberOfFaces > 1)
		{
			if(Header.NumberOfArrayElements > 0)
				return TARGET_CUBE_ARRAY;
			else
				return TARGET_CUBE;
		}
		else if(Header.NumberOfArrayElements > 0)
		{
			if(Header.PixelHeight == 0)
				return TARGET_1D_ARRAY;
			else
				return TARGET_2D_ARRAY;
		}
		else if(Header.PixelHeight == 0)
			return TARGET_1D;
		else if(Header.PixelDepth > 0)
			return TARGET_3D;
		else
			return TARGET_2D;
	}

	inline texture load_ktx10(char const* Data, std::size_t Size)
	{
		ktx_header10 Header;
		std::memcpy(&Header, Data, sizeof(Header));
		constexpr size_t MaxExtent = (size_t{1} << texture::max_mip_levels) - 1;
		if(Header.Endianness != 0x04030201 || !Header.PixelWidth || Header.PixelWidth > MaxExtent ||
			Header.PixelHeight > MaxExtent || Header.PixelDepth > MaxExtent ||
			(Header.NumberOfFaces != 1 && Header.NumberOfFaces != 6) ||
			(Header.NumberOfFaces == 6 && (Header.PixelWidth != Header.PixelHeight || Header.PixelDepth)) ||
			Header.BytesOfKeyValueData > Size - sizeof(Header))
			return texture();
		size_t Offset = sizeof(Header) + Header.BytesOfKeyValueData;

		gl GL(gl::PROFILE_KTX);
		gli::format const Format = GL.find(
			static_cast<gli::gl::internal_format>(Header.GLInternalFormat),
			static_cast<gli::gl::external_format>(Header.GLFormat),
			static_cast<gli::gl::type_format>(Header.GLType));
		if(Format == gli::FORMAT_UNDEFINED)
			return texture();

		const auto Extent = texture::extent_type(Header.PixelWidth,
			std::max(Header.PixelHeight, 1u), std::max(Header.PixelDepth, 1u));
		const size_t Levels = std::max(Header.NumberOfMipmapLevels, 1u);
		const size_t Layers = std::max(Header.NumberOfArrayElements, 1u);
		const size_t Faces = Header.NumberOfFaces;
		if(Levels > static_cast<size_t>(gli::levels(Extent)) || Layers > (Size - Offset) / Faces)
			return texture();

		struct MipLayout
		{
			size_t Offset, ImageStride, RowSize, RowStride, Rows;
		};
		std::array<MipLayout, texture::max_mip_levels> Layout;
		const bool Compressed = gli::is_compressed(Format);
		const size_t Images = Layers * Faces;
		const bool SeparateFaces = Faces == 6 && !Header.NumberOfArrayElements;
		const size_t ImagesInField = SeparateFaces ? 1 : Images;
		const size_t MaxSize = (std::numeric_limits<size_t>::max)() - 3;
		for(size_t Level = 0; Level < Levels; ++Level)
		{
			std::uint32_t ImageSize;
			if(Size - Offset < sizeof(ImageSize))
				return texture();
			std::memcpy(&ImageSize, Data + Offset, sizeof(ImageSize));
			Offset += sizeof(ImageSize);

			const size_t PackedSize = packed_image_size(Format, Extent, Level);
			if(!PackedSize || PackedSize > MaxSize)
				return texture();
			const size_t RowSize = Compressed ? PackedSize :
				static_cast<size_t>(std::max(Extent.x >> static_cast<int>(Level), 1)) * gli::block_size(Format);
			const size_t Rows = PackedSize / RowSize;
			size_t RowStride = Compressed ? RowSize : (RowSize + 3) & ~size_t(3);
			if(RowStride > MaxSize / Rows)
				return texture();
			const size_t StandardImageSize = RowStride * Rows;
			size_t ImageStride = SeparateFaces ? (StandardImageSize + 3) & ~size_t(3) : StandardImageSize;
			if(ImageSize % ImagesInField || ImageSize / ImagesInField != StandardImageSize)
			{
				// Older GLI writers packed the rows and stored the aggregate padded size, even for cubemaps.
				ImageStride = (PackedSize + 3) & ~size_t(3);
				if(ImageSize % Images || ImageSize / Images != ImageStride)
					return texture();
				RowStride = RowSize;
			}
			if(ImageStride > (Size - Offset) / Images)
				return texture();
			const size_t MipSize = ImageStride * Images;
			const size_t Padding = (4 - MipSize % 4) % 4;
			if(Padding > Size - Offset - MipSize)
				return texture();
			Layout[Level] = {Offset, ImageStride, RowSize, RowStride, Rows};
			Offset += MipSize + Padding;
		}

		texture Texture(detail::get_target(Header), Format, Extent, Layers, Faces, Levels);
		for(size_t Level = 0; Level < Levels; ++Level)
		{
			const auto& Mip = Layout[Level];
			for(size_t Layer = 0; Layer < Layers; ++Layer)
			for(size_t Face = 0; Face < Faces; ++Face)
			{
				const auto* Src = Data + Mip.Offset + (Layer * Faces + Face) * Mip.ImageStride;
				auto* Dst = static_cast<texture::data_type*>(Texture.data(Layer, Face, Level));
				if(Mip.RowSize == Mip.RowStride)
					std::memcpy(Dst, Src, Texture.size(Level));
				else
					for(size_t Row = 0; Row < Mip.Rows; ++Row)
						std::memcpy(Dst + Row * Mip.RowSize, Src + Row * Mip.RowStride, Mip.RowSize);
			}
		}

		return Texture;
	}
}//namespace detail

	inline texture load_ktx(char const* Data, std::size_t Size)
	{
		constexpr size_t IdentifierSize = sizeof(detail::FOURCC_KTX10);
		if(!Data || Size < IdentifierSize + sizeof(detail::ktx_header10) ||
			std::memcmp(Data, detail::FOURCC_KTX10, IdentifierSize) != 0)
			return texture();
		return detail::load_ktx10(Data + IdentifierSize, Size - IdentifierSize);
	}

	inline texture load_ktx(char const* Filename)
	{
		FILE* File = detail::open_file(Filename, "rb");
		if(!File)
			return texture();

		long Beg = std::ftell(File);
		std::fseek(File, 0, SEEK_END);
		long End = std::ftell(File);
		std::fseek(File, 0, SEEK_SET);

		std::vector<char> Data(static_cast<std::size_t>(End - Beg));

		std::fread(&Data[0], 1, Data.size(), File);
		std::fclose(File);

		return load_ktx(&Data[0], Data.size());
	}

	inline texture load_ktx(std::string const& Filename)
	{
		return load_ktx(Filename.c_str());
	}
}//namespace gli
