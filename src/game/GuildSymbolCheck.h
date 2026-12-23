#pragma once
// [2d-c2] Format check for guild symbols (Client-Audit Punkt 5).
//
// A guild symbol is the raw content of a JPEG file that the guild leader uploads
// (client: uiuploadmark.SymbolSelectDialog lists only "upload/*.jpg", 64 x 128 pixels;
// CGuildMarkUploader::__LoadSymbol). The server stores it and sends it unchanged to every
// client, which saves it as mark/<path>/<id>.jpg and loads it as a texture (DDS -> stb ->
// D3DX). Everything outside this exact shape is rejected before any image decoder sees it.
//
// Only the JPEG marker structure is walked (SOI, length-prefixed segments up to SOS, EOI
// as the last two bytes); no table and no entropy data is decoded. Bounds-checked, no allocation, no exceptions.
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

	enum EResult
	{
		RESULT_OK = 0,
		RESULT_EMPTY,			// no data
		RESULT_TOO_LARGE,		// more than MAX_BYTES
		RESULT_BAD_MAGIC,		// does not start with the JPEG SOI marker FF D8 FF
		RESULT_TRUNCATED,		// a segment runs past the end of the data, or no EOI at the end
		RESULT_BAD_MARKER,		// byte where a marker is expected is not 0xFF, or bad segment length
		RESULT_UNSUPPORTED,		// SOF type other than baseline/extended/progressive Huffman
		RESULT_BAD_FRAME,		// SOF header inconsistent (precision, components, length) or twice
		RESULT_BAD_SIZE,		// dimensions are not WIDTH x HEIGHT
		RESULT_NO_FRAME,		// SOS/EOI before any SOF
		RESULT_NO_SCAN,			// no SOS after the SOF
	};

	struct SInfo
	{
		unsigned width = 0;
		unsigned height = 0;
		unsigned components = 0;
		unsigned sofMarker = 0;	// 0xC0, 0xC1 or 0xC2
	};

	inline const char* ResultText(EResult eResult)
	{
		switch (eResult)
		{
			case RESULT_OK:				return "ok";
			case RESULT_EMPTY:			return "empty";
			case RESULT_TOO_LARGE:		return "too large";
			case RESULT_BAD_MAGIC:		return "not a JPEG (magic)";
			case RESULT_TRUNCATED:		return "truncated";
			case RESULT_BAD_MARKER:		return "bad marker/segment";
			case RESULT_UNSUPPORTED:	return "unsupported JPEG type";
			case RESULT_BAD_FRAME:		return "bad frame header";
			case RESULT_BAD_SIZE:		return "wrong dimensions";
			case RESULT_NO_FRAME:		return "no frame header";
			case RESULT_NO_SCAN:		return "no scan";
		}
		return "unknown";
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

		if (uSize < 3 || pData[0] != 0xFF || pData[1] != 0xD8 || pData[2] != 0xFF)
			return RESULT_BAD_MAGIC;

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

				if (pInfo)
					*pInfo = kInfo;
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
				{
					if (pInfo)
						*pInfo = kInfo;
					return RESULT_BAD_SIZE;
				}

				bFrame = true;
			}

			uPos += uLen;
		}
	}
}
