// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
// Gegenereerd door tools/gen-tgp.py - niet met de hand wijzigen.
void Machine::copro_reset()
{
	m_v60_copro_ram_adr = 0;
	m_copro_ram_adr[0] = 0;
	m_copro_ram_adr[1] = 0;
	m_copro_ram_adr[2] = 0;
	m_copro_ram_adr[3] = 0;
	m_copro_sincos_base = 0;
	m_copro_inv_base = 0;
	m_copro_isqrt_base = 0;
	std::fill(std::begin(m_copro_atan_base), std::end(m_copro_atan_base), 0);
	std::fill(std::begin(m_v60_copro_ram_latch), std::end(m_v60_copro_ram_latch), 0);
	memset(m_copro_ram_data, 0, 0x2000*4);
}

u16 Machine::v60_copro_ram_adr_r()
{
	return m_v60_copro_ram_adr;
}

void Machine::v60_copro_ram_adr_w(offs_t offset, u16 data, u16 mem_mask)
{
	COMBINE_DATA(&m_v60_copro_ram_adr);
}

u16 Machine::v60_copro_ram_r(offs_t offset)
{
	u16 r;
	if (!offset)
		r = m_copro_ram_data[m_v60_copro_ram_adr & 0x1fff];

	else {
		r = m_copro_ram_data[m_v60_copro_ram_adr & 0x1fff] >> 16;

		if(m_v60_copro_ram_adr & 0x8000)
			m_v60_copro_ram_adr ++;
	}

	return r;
}

void Machine::v60_copro_ram_w(offs_t offset, u16 data, u16 mem_mask)
{
	COMBINE_DATA(m_v60_copro_ram_latch + offset);

	if (offset) {
		u32 v = m_v60_copro_ram_latch[0] | (m_v60_copro_ram_latch[1] << 16);
		m_copro_ram_data[m_v60_copro_ram_adr & 0x1fff] = v;
		if(m_v60_copro_ram_adr & 0x8000)
			m_v60_copro_ram_adr++;
	}
}

u16 Machine::v60_copro_fifo_r(offs_t offset)
{
	if (!offset) {
		m_v60_copro_fifo_r = m_copro_fifo_out->pop();
		return m_v60_copro_fifo_r;

	} else
		return m_v60_copro_fifo_r >> 16;
}

void Machine::v60_copro_fifo_w(offs_t offset, u16 data)
{
	if(offset) {
		m_v60_copro_fifo_w = (m_v60_copro_fifo_w & 0x0000ffff) | (data << 16);
		m_copro_fifo_in->push(u32(m_v60_copro_fifo_w));

	} else
		m_v60_copro_fifo_w = (m_v60_copro_fifo_w & 0xffff0000) | data;
}

void Machine::copro_ramadr_w(offs_t offset, u32 data, u32 mem_mask)
{
	COMBINE_DATA(&m_copro_ram_adr[offset >> 3]);
}

u32 Machine::copro_ramadr_r(offs_t offset)
{
	return m_copro_ram_adr[offset >> 3];
}

// Sega Model 1 stores vertices to test in RAM at 4 bytes each (X, Y, Z, radius)
// so a loop wanting to walk all of the X positions needs to skip 4 bytes each time.
// Page 4 of the coprocessor RAM (0x40000) is used for this purpose, and the low bits
// of the address are used to select which of the 4 values is being read/written.

void Machine::copro_ramdata_w(offs_t offset, u32 data, u32 mem_mask)
{
	COMBINE_DATA(&m_copro_ram_data[m_copro_ram_adr[offset >> 3] & 0x1fff]);
	m_copro_ram_adr[offset >> 3] += (m_copro_ram_adr[offset >> 3] & 0x40000) ? 4 : 1;
}

u32 Machine::copro_ramdata_r(offs_t offset)
{
	u32 val = m_copro_ram_data[m_copro_ram_adr[offset >> 3] & 0x1fff];
	if(!machine().side_effects_disabled())
		m_copro_ram_adr[offset >> 3] += (m_copro_ram_adr[offset >> 3] & 0x40000) ? 4 : 1;
	return val;
}



void Machine::copro_sincos_w(offs_t offset, u32 data, u32 mem_mask)
{
	COMBINE_DATA(&m_copro_sincos_base);
}

u32 Machine::copro_sincos_r(offs_t offset)
{
	offs_t ang = m_copro_sincos_base + offset * 0x4000;
	offs_t index = ang & 0x3fff;
	if (ang & 0x4000)
		index = std::min(0x4000 - (int)index, 0x3fff);
	u32 result = m_copro_tables[index];
	if(ang & 0x8000)
		result ^= 0x80000000;
	return result;
}

void Machine::copro_inv_w(offs_t offset, u32 data, u32 mem_mask)
{
	COMBINE_DATA(&m_copro_inv_base);
}

u32 Machine::copro_inv_r(offs_t offset)
{
	offs_t index = ((m_copro_inv_base >> 9) & 0x3ffe) | (offset & 1);
	u32 result = m_copro_tables[index | 0x8000];
	u8 bexp = (m_copro_inv_base >> 23) & 0xff;
	u8 exp = (result >> 23) + (0x7f - bexp);
	result = (result & 0x807fffff) | (exp << 23);
	if(m_copro_inv_base & 0x80000000)
		result ^= 0x80000000;
	return result;
}

void Machine::copro_isqrt_w(offs_t offset, u32 data, u32 mem_mask)
{
	COMBINE_DATA(&m_copro_isqrt_base);
}

u32 Machine::copro_isqrt_r(offs_t offset)
{
	offs_t index = 0x2000 ^ (((m_copro_isqrt_base>> 10) & 0x3ffe) | (offset & 1));
	u32 result = m_copro_tables[index | 0xc000];
	u8 bexp = (m_copro_isqrt_base >> 24) & 0x7f;
	u8 exp = (result >> 23) + (0x3f - bexp);
	result = (result & 0x807fffff) | (exp << 23);
	if(!(offset & 1))
		result &= 0x7fffffff;
	return result;
}

void Machine::copro_atan_w(offs_t offset, u32 data, u32 mem_mask)
{
	COMBINE_DATA(&m_copro_atan_base[offset]);
}

u32 Machine::copro_atan_r()
{
	u32 idx = m_copro_atan_base[3] & 0xffff;
	if(idx & 0xc000)
		idx = 0x3fff;
	u32 result = m_copro_tables[idx | 0x4000];

	// Correct for table bug, it seems that the hardware does something equivalent somehow,
	// or maybe there are boards with updated opr roms

	u16 dt = (result >> 16) + result;
	if(dt & 0x001) {
		if((result & 0x00f) == 0x00e)
			result -= 0x00000001;
		else
			result -= 0x00010000;
	}
	if(dt & 0x010) {
		if((result & 0x0f0) == 0x0e0)
			result -= 0x00000010;
		else
			result -= 0x00100000;
	}
	if(dt & 0x100) {
		if((result & 0xf00) == 0xe00)
			result -= 0x00000100;
		else
			result -= 0x01000000;
	}

	bool s0 = m_copro_atan_base[0] & 0x80000000;
	bool s1 = m_copro_atan_base[1] & 0x80000000;
	bool s2 = m_copro_atan_base[2] & 0x80000000;

	if(s0 ^ s1 ^ s2)
		result >>= 16;
	if(s2)
		result += 0x4000;
	if((s0 && !s2) || (s1 && s2))
		result += 0x8000;

	return result & 0xffff;
}

void Machine::copro_data_w(offs_t offset, u32 data, u32 mem_mask)
{
	COMBINE_DATA(&m_copro_data_base);
}

u32 Machine::copro_data_r(offs_t offset)
{
	offs_t index = (m_copro_data_base & ~0x7fff) | offset;
	index &= (m_copro_data->bytes() >> 2) - 1;
	return m_copro_data->as_u32(index);
}
