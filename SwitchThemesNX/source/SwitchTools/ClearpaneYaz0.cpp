// Added for Clearpane (2026-12-23): see ClearpaneYaz0.hpp.
//
// Yaz0::Compress takes, at every position, the longest match among the positions before it, and the nearest of equally
// long ones. Only positions that start with the same three bytes can match, so it's enough to walk those, nearest
// first: they're chained per hash of their three bytes.
#include "ClearpaneYaz0.hpp"

#include <algorithm>

namespace
{
	// How far back Yaz0::Compress looks at level 3 (its own expression; the farthest position it tries is one nearer)
	constexpr int MaxBack = (int)(0x10e0 * (3 / 9.0) - 0x0e0);
	constexpr int MaxLength = 0x111;
	constexpr int HashBits = 15;
	constexpr int Ring = 2048; // positions whose chain links are kept: a power of two past MaxBack
	static_assert(Ring > MaxBack);

	uint32_t Hash(const uint8_t* p)
	{
		const uint32_t v = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
		return (v * 2654435761u) >> (32 - HashBits);
	}

	void PushU32(std::vector<uint8_t>& out, uint32_t v)
	{
		for (int shift = 24; shift >= 0; shift -= 8)
			out.push_back((uint8_t)(v >> shift));
	}
}

std::vector<uint8_t> ClearpaneYaz0::Compress(const std::vector<uint8_t>& data, int align)
{
	const uint8_t* const d = data.data();
	const int length = (int)data.size();

	std::vector<uint8_t> out;
	out.reserve(data.size() + data.size() / 8 + 0x20);
	for (const char c : { 'Y', 'a', 'z', '0' })
		out.push_back((uint8_t)c);
	PushU32(out, (uint32_t)length);
	PushU32(out, (uint32_t)align);
	PushU32(out, 0);

	std::vector<int> last(1u << HashBits, -1); // the latest position with this hash
	std::vector<int> before(Ring, -1);         // the one before it, by position
	int pos = 0, known = 0;                    // positions below `known` are in the chains
	while (pos < length)
	{
		const size_t header = out.size();
		out.push_back(0);
		uint8_t bits = 0;
		int count = 0;
		for (; count < 8 && pos < length; count++)
		{
			for (; known < pos; known++)
			{
				if (known + 2 >= length)
					continue;
				const uint32_t h = Hash(d + known);
				before[known % Ring] = last[h];
				last[h] = known;
			}

			const int most = std::min(length - pos, MaxLength);
			int best = 2, back = 0;
			if (most > 2)
			{
				const int stop = pos - std::min(pos, MaxBack);
				for (int q = last[Hash(d + pos)]; q > stop; q = before[q % Ring])
				{
					if (d[q + best] != d[pos + best])
						continue; // it can't be longer than the best one
					int n = 0;
					while (n < most && d[q + n] == d[pos + n])
						n++;
					if (n <= best)
						continue;
					best = n;
					back = pos - q;
					if (n == most)
						break;
				}
			}

			bits = (uint8_t)(bits << 1);
			if (!back)
			{
				out.push_back(d[pos++]);
				bits |= 1;
				continue;
			}
			if (best >= 0x12)
			{
				out.push_back((uint8_t)((back - 1) >> 8));
				out.push_back((uint8_t)(back - 1));
				out.push_back((uint8_t)(best - 0x12));
			}
			else
			{
				out.push_back((uint8_t)(((back - 1) >> 8) | ((best - 2) << 4)));
				out.push_back((uint8_t)(back - 1));
			}
			pos += best;
		}
		out[header] = (uint8_t)(bits << (8 - count));
	}
	while (out.size() % 4)
		out.push_back(0);
	return out;
}
