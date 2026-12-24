#pragma once
// [2d-c2] Format check for guild symbols (Client-Audit Punkt 5), extended to PNG and TGA
// (Einzelauftrag 24.12.2026 "Gildensymbol auch als PNG/TGA (Transparenz)").
//
// A guild symbol is the raw content of an image file that the guild leader uploads
// (client: uiuploadmark.SymbolSelectDialog lists "upload/*.jpg|png|tga", 64 x 128 pixels;
// CGuildMarkUploader::__LoadSymbol). The server stores it and sends it unchanged to every
// client, which saves it as mark/<path>/<id>.jpg (the name is only the cache name, the format
// is recognised by content) and decodes it with stb_image only (CGraphicImageTexture, [2d-c6]).
// Everything outside the exact shapes below is rejected before any image decoder sees it.
//
// Accepted (format chosen by the first bytes, exactly 64 x 128 pixels, at most MAX_BYTES):
// - JPEG: FF D8 FF; length-prefixed segments up to SOS; one SOF0/SOF1/SOF2 (Huffman
//   baseline/extended/progressive), 8 bit, 1 or 3 components; EOI as the last two bytes.
// - PNG: 8-byte signature; every chunk inside the data with valid length, letters as type
//   and correct CRC; IHDR first (13 bytes) with a bit depth / colour type pair allowed by the
//   PNG specification (grey 1/2/4/8/16, RGB 8/16, palette 1/2/4/8, grey+alpha 8/16,
//   RGBA 8/16), compression/filter 0, interlace 0 or 1; PLTE (palette: required, before IDAT,
//   at most 2^depth entries); tRNS (palette, grey, RGB) before IDAT; IDAT chunks consecutive,
//   the first one starts with a valid zlib header; IEND (empty) last, nothing after it.
//   APNG (acTL/fcTL/fdAT), Apple CgBI and unknown critical chunks are rejected; unknown
//   ancillary chunks are allowed (stb_image skips them).
// - TGA: 18-byte header, no colour map, image type 2 (true colour) or 10 (true colour RLE),
//   24 or 32 bits per pixel, alpha bits 0 (or 8 with 32 bit), no interleave; pixel data
//   complete (type 2: exact size; type 10: RLE packets walked, exactly 64*128 pixels, no packet
//   past the last pixel); after the pixels nothing or a TGA 2.0 footer ("TRUEVISION-XFILE.").
//   Colour-mapped (1, 9) and grey (3, 11) TGAs are rejected.
//
// Only the container structure is walked; no compressed data (Huffman, deflate) is decoded.
// Bounds-checked, no allocation, no exceptions.
// The same file exists in m2dev-server-src (src/game) and m2dev-client-src (src/UserInterface).

#include <cstddef>
#include <cstdint>

namespace GuildSymbolCheck
{
	enum : unsigned
	{
		WIDTH = 64,
		HEIGHT = 128,
		MAX_BYTES = 64 * 1024,	// server limit since the original code (input_login.cpp)
	};

	enum EFormat
	{
		FORMAT_NONE = 0,
		FORMAT_JPEG,
		FORMAT_PNG,
		FORMAT_TGA,
	};

	enum EResult
	{
		RESULT_OK = 0,
		RESULT_EMPTY,			// no data
		RESULT_TOO_LARGE,		// more than MAX_BYTES
		RESULT_BAD_MAGIC,		// neither JPEG (FF D8 FF), PNG (signature) nor TGA (header bytes 1/2)
		RESULT_TRUNCATED,		// a segment/chunk/pixel run goes past the end of the data, or no end marker
		RESULT_BAD_MARKER,		// bad marker, segment length, chunk type/length/order or RLE packet
		RESULT_UNSUPPORTED,		// recognised, but a variant that is not accepted (see above)
		RESULT_BAD_FRAME,		// image header inconsistent (precision, components, depth, length) or twice
		RESULT_BAD_SIZE,		// dimensions are not WIDTH x HEIGHT
		RESULT_NO_FRAME,		// image data before the image header
		RESULT_NO_SCAN,			// no image data
		RESULT_BAD_CRC,			// PNG chunk CRC does not match
		RESULT_TRAILING_DATA,	// data after the end of the image (PNG after IEND, TGA without footer)
	};

	struct SInfo
	{
		unsigned width = 0;
		unsigned height = 0;
		unsigned components = 0;	// as stb_image reports them (alpha included)
		unsigned sofMarker = 0;		// JPEG: 0xC0, 0xC1 or 0xC2
		EFormat format = FORMAT_NONE;
		bool alpha = false;			// PNG with alpha channel or tRNS, TGA with 32 bit
	};

	inline const char* FormatText(EFormat eFormat)
	{
		switch (eFormat)
		{
			case FORMAT_NONE:	return "-";
			case FORMAT_JPEG:	return "JPEG";
			case FORMAT_PNG:	return "PNG";
			case FORMAT_TGA:	return "TGA";
		}
		return "unknown";
	}

	inline const char* ResultText(EResult eResult)
	{
		switch (eResult)
		{
			case RESULT_OK:				return "ok";
			case RESULT_EMPTY:			return "empty";
			case RESULT_TOO_LARGE:		return "too large";
			case RESULT_BAD_MAGIC:		return "not a JPEG/PNG/TGA (magic)";
			case RESULT_TRUNCATED:		return "truncated";
			case RESULT_BAD_MARKER:		return "bad marker/segment/chunk";
			case RESULT_UNSUPPORTED:	return "unsupported image type";
			case RESULT_BAD_FRAME:		return "bad image header";
			case RESULT_BAD_SIZE:		return "wrong dimensions";
			case RESULT_NO_FRAME:		return "no image header";
			case RESULT_NO_SCAN:		return "no image data";
			case RESULT_BAD_CRC:		return "bad chunk CRC";
			case RESULT_TRAILING_DATA:	return "data after the image end";
		}
		return "unknown";
	}

	namespace Detail
	{
		inline uint32_t Be32(const uint8_t* p)
		{
			return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16)
				| (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
		}

		inline uint32_t Le32(const uint8_t* p)
		{
			return (static_cast<uint32_t>(p[3]) << 24) | (static_cast<uint32_t>(p[2]) << 16)
				| (static_cast<uint32_t>(p[1]) << 8) | static_cast<uint32_t>(p[0]);
		}

		inline unsigned Le16(const uint8_t* p)
		{
			return static_cast<unsigned>(p[0]) | (static_cast<unsigned>(p[1]) << 8);
		}

		// CRC-32 as used by PNG (ISO 3309 / ITU-T V.42, reflected polynomial 0xEDB88320)
		inline uint32_t Crc32(const uint8_t* p, size_t uLen)
		{
			uint32_t uCrc = 0xFFFFFFFFu;
			for (size_t i = 0; i < uLen; ++i)
			{
				uCrc ^= p[i];
				for (int k = 0; k < 8; ++k)
					uCrc = (uCrc >> 1) ^ (0xEDB88320u & (0u - (uCrc & 1u)));
			}
			return uCrc ^ 0xFFFFFFFFu;
		}

		inline bool HasPngSignature(const uint8_t* p, size_t uSize)
		{
			static const uint8_t c_abySig[8] = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
			if (uSize < 8)
				return false;
			for (int i = 0; i < 8; ++i)
				if (p[i] != c_abySig[i])
					return false;
			return true;
		}

		// TGA has no magic: byte 1 is the colour map type (0/1), byte 2 the image type.
		// Only used to choose the TGA check (and its error message).
		inline bool LooksLikeTga(const uint8_t* p, size_t uSize)
		{
			if (uSize < 3 || p[1] > 1)
				return false;
			const unsigned t = p[2];
			return t == 1 || t == 2 || t == 3 || t == 9 || t == 10 || t == 11;
		}

		inline EResult CheckJpeg(const uint8_t* pData, size_t uSize, SInfo& kInfo)
		{
			bool bFrame = false;
			size_t uPos = 2;

			for (;;)
			{
				if (uPos >= uSize)
					return bFrame ? RESULT_NO_SCAN : RESULT_TRUNCATED;

				if (pData[uPos] != 0xFF)
					return RESULT_BAD_MARKER;

				// fill bytes (any number of 0xFF before the marker code)
				while (uPos < uSize && pData[uPos] == 0xFF)
					++uPos;

				if (uPos >= uSize)
					return RESULT_TRUNCATED;

				const unsigned uMarker = pData[uPos++];

				// standalone markers without a length field
				if (uMarker == 0x01 || (uMarker >= 0xD0 && uMarker <= 0xD7))
					continue;

				if (uMarker == 0x00 || uMarker == 0xD8)
					return RESULT_BAD_MARKER;

				if (uMarker == 0xD9)	// EOI
					return bFrame ? RESULT_NO_SCAN : RESULT_NO_FRAME;

				if (uSize - uPos < 2)
					return RESULT_TRUNCATED;

				const size_t uLen = (static_cast<size_t>(pData[uPos]) << 8) | pData[uPos + 1];
				if (uLen < 2)
					return RESULT_BAD_MARKER;

				if (uSize - uPos < uLen)
					return RESULT_TRUNCATED;

				const uint8_t* pSeg = pData + uPos + 2;	// segment payload
				const size_t uSegLen = uLen - 2;

				if (uMarker == 0xDA)	// SOS: the header part ends here
				{
					if (!bFrame)
						return RESULT_NO_FRAME;

					// Ns (1..4 and not more than in the frame) and its length must fit
					if (uSegLen < 1)
						return RESULT_BAD_MARKER;

					const unsigned uNs = pSeg[0];
					if (uNs < 1 || uNs > kInfo.components || uSegLen != 1 + 2 * static_cast<size_t>(uNs) + 3)
						return RESULT_BAD_MARKER;

					// some entropy-coded data must follow the scan header, and the file must end
					// with EOI (FF D9): a cut-off file is rejected here instead of in a decoder
					if (uSize - uPos - uLen < 2)
						return RESULT_TRUNCATED;

					if (pData[uSize - 2] != 0xFF || pData[uSize - 1] != 0xD9)
						return RESULT_TRUNCATED;

					return RESULT_OK;
				}

				const bool bSof = (uMarker >= 0xC0 && uMarker <= 0xCF)
					&& uMarker != 0xC4 && uMarker != 0xC8 && uMarker != 0xCC;	// DHT, JPG, DAC

				if (bSof)
				{
					if (uMarker != 0xC0 && uMarker != 0xC1 && uMarker != 0xC2)
						return RESULT_UNSUPPORTED;	// lossless, hierarchical, arithmetic

					if (bFrame)
						return RESULT_BAD_FRAME;

					if (uSegLen < 6)
						return RESULT_BAD_FRAME;

					const unsigned uPrecision = pSeg[0];
					const unsigned uHeight = (static_cast<unsigned>(pSeg[1]) << 8) | pSeg[2];
					const unsigned uWidth = (static_cast<unsigned>(pSeg[3]) << 8) | pSeg[4];
					const unsigned uComp = pSeg[5];

					if (uPrecision != 8)
						return RESULT_BAD_FRAME;

					if (uComp != 1 && uComp != 3)
						return RESULT_BAD_FRAME;

					if (uSegLen != 6 + 3 * static_cast<size_t>(uComp))
						return RESULT_BAD_FRAME;

					for (unsigned i = 0; i < uComp; ++i)
					{
						const unsigned uSampling = pSeg[6 + 3 * i + 1];
						const unsigned uH = uSampling >> 4, uV = uSampling & 0x0F;
						if (uH < 1 || uH > 4 || uV < 1 || uV > 4 || pSeg[6 + 3 * i + 2] > 3)
							return RESULT_BAD_FRAME;
					}

					kInfo.width = uWidth;
					kInfo.height = uHeight;
					kInfo.components = uComp;
					kInfo.sofMarker = uMarker;

					if (uWidth != WIDTH || uHeight != HEIGHT)
						return RESULT_BAD_SIZE;

					bFrame = true;
				}

				uPos += uLen;
			}
		}

		inline EResult CheckPng(const uint8_t* pData, size_t uSize, SInfo& kInfo)
		{
			enum : uint32_t
			{
				CHUNK_IHDR = 0x49484452, CHUNK_PLTE = 0x504C5445, CHUNK_IDAT = 0x49444154,
				CHUNK_IEND = 0x49454E44, CHUNK_TRNS = 0x74524E53, CHUNK_ACTL = 0x6163544C,
				CHUNK_FCTL = 0x6663544C, CHUNK_FDAT = 0x66644154, CHUNK_CGBI = 0x43674249,
			};

			bool bHeader = false, bPalette = false, bTrns = false, bIdat = false, bIdatDone = false;
			unsigned uDepth = 0, uColorType = 0, uPaletteEntries = 0;
			size_t uPos = 8;

			for (;;)
			{
				// length (4) + type (4) + CRC (4) at least; the data ends before IEND otherwise
				if (uSize - uPos < 12)
					return RESULT_TRUNCATED;

				const uint32_t uLen = Be32(pData + uPos);
				if (uLen > 0x7FFFFFFFu)
					return RESULT_BAD_MARKER;

				if (uSize - uPos - 12 < uLen)
					return RESULT_TRUNCATED;

				const uint8_t* pType = pData + uPos + 4;
				const uint8_t* pChunk = pType + 4;

				for (int i = 0; i < 4; ++i)
				{
					const uint8_t c = pType[i];
					if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')))
						return RESULT_BAD_MARKER;
				}

				if (Crc32(pType, 4 + static_cast<size_t>(uLen)) != Be32(pChunk + uLen))
					return RESULT_BAD_CRC;

				const uint32_t uType = Be32(pType);
				const size_t uNext = uPos + 12 + uLen;

				if (bIdat && uType != CHUNK_IDAT)
					bIdatDone = true;

				if (!bHeader && uType != CHUNK_IHDR)
					return RESULT_NO_FRAME;

				switch (uType)
				{
					case CHUNK_IHDR:
					{
						if (bHeader || uLen != 13)
							return RESULT_BAD_FRAME;

						const uint32_t uWidth = Be32(pChunk);
						const uint32_t uHeight = Be32(pChunk + 4);
						uDepth = pChunk[8];
						uColorType = pChunk[9];

						bool bValid = false;
						switch (uColorType)
						{
							case 0: bValid = uDepth == 1 || uDepth == 2 || uDepth == 4 || uDepth == 8 || uDepth == 16; kInfo.components = 1; break;
							case 2: bValid = uDepth == 8 || uDepth == 16; kInfo.components = 3; break;
							case 3: bValid = uDepth == 1 || uDepth == 2 || uDepth == 4 || uDepth == 8; kInfo.components = 3; break;
							case 4: bValid = uDepth == 8 || uDepth == 16; kInfo.components = 2; break;
							case 6: bValid = uDepth == 8 || uDepth == 16; kInfo.components = 4; break;
							default: break;
						}

						// compression method 0, filter method 0, interlace none or Adam7
						if (!bValid || pChunk[10] != 0 || pChunk[11] != 0 || pChunk[12] > 1)
						{
							kInfo.components = 0;
							return RESULT_BAD_FRAME;
						}

						kInfo.width = uWidth > 0xFFFFu ? 0xFFFFu : uWidth;
						kInfo.height = uHeight > 0xFFFFu ? 0xFFFFu : uHeight;
						kInfo.alpha = uColorType == 4 || uColorType == 6;

						if (uWidth != WIDTH || uHeight != HEIGHT)
							return RESULT_BAD_SIZE;

						bHeader = true;
						break;
					}

					case CHUNK_PLTE:
						// optional (suggested palette) for RGB/RGBA, required for palette images,
						// not allowed for grey; once and before the image data
						if (bPalette || bIdat || bTrns || uColorType == 0 || uColorType == 4)
							return RESULT_BAD_MARKER;
						if (uLen == 0 || uLen % 3 != 0 || uLen / 3 > 256)
							return RESULT_BAD_MARKER;
						if (uColorType == 3 && uLen / 3 > (1u << uDepth))
							return RESULT_BAD_MARKER;
						uPaletteEntries = uLen / 3;
						bPalette = true;
						break;

					case CHUNK_TRNS:
						if (bTrns || bIdat)
							return RESULT_BAD_MARKER;
						if (uColorType == 3)
						{
							if (!bPalette || uLen == 0 || uLen > uPaletteEntries)
								return RESULT_BAD_MARKER;
							kInfo.components = 4;
						}
						else if (uColorType == 0 || uColorType == 2)
						{
							if (uLen != (uColorType == 0 ? 2u : 6u))
								return RESULT_BAD_MARKER;
							kInfo.components += 1;
						}
						else
							return RESULT_BAD_MARKER;	// grey+alpha / RGBA already have alpha
						kInfo.alpha = true;
						bTrns = true;
						break;

					case CHUNK_IDAT:
						if (bIdatDone)
							return RESULT_BAD_MARKER;	// IDAT chunks must be consecutive
						if (uColorType == 3 && !bPalette)
							return RESULT_BAD_MARKER;
						if (!bIdat)
						{
							// zlib header (RFC 1950): deflate, window <= 32 KB, check bits, no preset dictionary
							if (uLen < 2)
								return RESULT_BAD_FRAME;
							const unsigned uCmf = pChunk[0], uFlg = pChunk[1];
							if ((uCmf & 0x0F) != 8 || (uCmf >> 4) > 7 || ((uCmf << 8) | uFlg) % 31 != 0 || (uFlg & 0x20) != 0)
								return RESULT_BAD_FRAME;
						}
						bIdat = true;
						break;

					case CHUNK_IEND:
						if (!bIdat)
							return RESULT_NO_SCAN;
						if (uLen != 0)
							return RESULT_BAD_MARKER;
						if (uNext != uSize)
							return RESULT_TRAILING_DATA;
						return RESULT_OK;

					case CHUNK_ACTL:	// APNG
					case CHUNK_FCTL:
					case CHUNK_FDAT:
					case CHUNK_CGBI:	// Apple "optimised" PNG
						return RESULT_UNSUPPORTED;

					default:
						// unknown critical chunk (upper-case first letter): stb_image fails as well
						if ((pType[0] & 0x20) == 0)
							return RESULT_UNSUPPORTED;
						break;	// ancillary chunk: skipped like stb_image does
				}

				uPos = uNext;
			}
		}

		inline EResult CheckTga(const uint8_t* pData, size_t uSize, SInfo& kInfo)
		{
			constexpr size_t HEADER = 18;
			constexpr size_t FOOTER = 26;
			constexpr size_t EXTENSION = 495;
			static const char c_szFooterSig[] = "TRUEVISION-XFILE.";	// + terminating 0, 18 bytes

			if (uSize < HEADER)
				return RESULT_TRUNCATED;

			const unsigned uIdLen = pData[0];
			const unsigned uColorMapType = pData[1];
			const unsigned uImageType = pData[2];
			const unsigned uBpp = pData[16];
			const unsigned uDesc = pData[17];

			if (uColorMapType != 0 || (uImageType != 2 && uImageType != 10))
				return RESULT_UNSUPPORTED;	// colour-mapped or grey

			for (size_t i = 3; i < 8; ++i)	// colour map specification must be empty
				if (pData[i] != 0)
					return RESULT_BAD_FRAME;

			if (uBpp != 24 && uBpp != 32)
				return RESULT_UNSUPPORTED;	// 8/15/16 bit

			const unsigned uAlphaBits = uDesc & 0x0F;
			if ((uBpp == 24 && uAlphaBits != 0) || (uBpp == 32 && uAlphaBits != 0 && uAlphaBits != 8))
				return RESULT_BAD_FRAME;
			if ((uDesc & 0xC0) != 0)		// interleaving (obsolete)
				return RESULT_BAD_FRAME;

			kInfo.width = Le16(pData + 12);
			kInfo.height = Le16(pData + 14);
			kInfo.components = uBpp / 8;
			kInfo.alpha = uBpp == 32;

			if (kInfo.width != WIDTH || kInfo.height != HEIGHT)
				return RESULT_BAD_SIZE;

			const size_t uPixelBytes = uBpp / 8;
			const size_t uPixels = static_cast<size_t>(WIDTH) * HEIGHT;
			size_t uPos = HEADER + uIdLen;
			if (uPos > uSize)
				return RESULT_TRUNCATED;

			if (uImageType == 2)
			{
				if (uSize - uPos < uPixels * uPixelBytes)
					return RESULT_TRUNCATED;
				uPos += uPixels * uPixelBytes;
			}
			else
			{
				size_t uCount = 0;
				while (uCount < uPixels)
				{
					if (uPos >= uSize)
						return RESULT_TRUNCATED;
					const unsigned uPacket = pData[uPos++];
					const size_t uRun = (uPacket & 0x7F) + 1;
					if (uRun > uPixels - uCount)
						return RESULT_BAD_MARKER;	// packet runs past the last pixel
					const size_t uData = (uPacket & 0x80) ? uPixelBytes : uRun * uPixelBytes;
					if (uSize - uPos < uData)
						return RESULT_TRUNCATED;
					uPos += uData;
					uCount += uRun;
				}
			}

			if (uPos == uSize)
				return RESULT_OK;

			// TGA 2.0: extension/developer area + 26-byte footer at the very end
			if (uSize - uPos < FOOTER)
				return RESULT_TRAILING_DATA;

			const size_t uFooter = uSize - FOOTER;
			for (size_t i = 0; i < sizeof(c_szFooterSig); ++i)
				if (pData[uFooter + 8 + i] != static_cast<uint8_t>(c_szFooterSig[i]))
					return RESULT_TRAILING_DATA;

			const uint32_t uExt = Le32(pData + uFooter);
			const uint32_t uDev = Le32(pData + uFooter + 4);

			if (uExt != 0)
			{
				if (uExt < uPos || uExt > uFooter || uFooter - uExt < EXTENSION || Le16(pData + uExt) != EXTENSION)
					return RESULT_BAD_MARKER;
			}

			if (uDev != 0 && (uDev < uPos || uDev >= uFooter))
				return RESULT_BAD_MARKER;

			return RESULT_OK;
		}
	}

	inline EResult Check(const uint8_t* pData, size_t uSize, SInfo* pInfo = nullptr)
	{
		SInfo kInfo;
		if (pInfo)
			*pInfo = kInfo;

		if (!pData || uSize == 0)
			return RESULT_EMPTY;

		if (uSize > MAX_BYTES)
			return RESULT_TOO_LARGE;

		EResult eResult;
		if (uSize >= 3 && pData[0] == 0xFF && pData[1] == 0xD8 && pData[2] == 0xFF)
		{
			kInfo.format = FORMAT_JPEG;
			eResult = Detail::CheckJpeg(pData, uSize, kInfo);
		}
		else if (Detail::HasPngSignature(pData, uSize))
		{
			kInfo.format = FORMAT_PNG;
			eResult = Detail::CheckPng(pData, uSize, kInfo);
		}
		else if (Detail::LooksLikeTga(pData, uSize))
		{
			kInfo.format = FORMAT_TGA;
			eResult = Detail::CheckTga(pData, uSize, kInfo);
		}
		else
			return RESULT_BAD_MAGIC;

		if (pInfo)
			*pInfo = kInfo;
		return eResult;
	}
}
