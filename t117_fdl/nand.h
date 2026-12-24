
#define NAND_BASE 0x21a00000
#define NAND_CR(x) MEM4(NAND_BASE + (x))

static uint8_t nand_cs, nand_type;

static void nand_init1(void) {
	MEM4(0x402e0000) |= 0x100000;
	MEM4(0x402e00b0) |= 0x1000;

	NAND_CR(0x24) |= 0x1000;
	NAND_CR(0x194) = 0;
	NAND_CR(0x174) = 0;
	NAND_CR(0x160) = 0;
	NAND_CR(0x15c) = 0;
	NAND_CR(0x184) = 0;
	NAND_CR(0x164) = 0;
	NAND_CR(0x158) = 0;
	NAND_CR(0x154) = 0;
	NAND_CR(0x180) = 0;
	NAND_CR(0x18c) = 0;
	NAND_CR(0x190) = 0;
	NAND_CR(0x188) = 0;
	NAND_CR(0x17c) = 0;
	NAND_CR(0x168) = 0;
	NAND_CR(0x16c) = 0;
	NAND_CR(0x178) = 0;
	NAND_CR(0x170) = 0;
	NAND_CR(0x594) = 0x300000;
	NAND_CR(0x574) = 0x300080;
	NAND_CR(0x560) = 0x300000;
	NAND_CR(0x55c) = 0x300000;
	NAND_CR(0x584) = 0x300000;
	NAND_CR(0x564) = 0x300000;
	NAND_CR(0x554) = 0x300000;
	NAND_CR(0x580) = 0x300000;
	NAND_CR(0x58c) = 0x300000;
	NAND_CR(0x590) = 0x300000;
	NAND_CR(0x588) = 0x300000;
	NAND_CR(0x57c) = 0x300000;
	NAND_CR(0x568) = 0x300000;
	NAND_CR(0x56c) = 0x300000;
	NAND_CR(0x578) = 0x300000;
	NAND_CR(0x570) = 0x300000;
	NAND_CR(0x558) = 0x301000;
}

static void nand_init(void) {
	// set freq
	MEM4(0x21500060) = 3; // 8 in some FDL2
	MEM4(0x21500024) |= 2;

	MEM4(0x20e00000) |= 0x200;
	MEM4(0x20e00004) |= 0x80; // reset
	DELAY(1000)
	MEM4(0x20e00004) &= ~0x80;

	nand_init1();
}

static void nand_clear(void) {
	NAND_CR(0x10) |= 0xf00;
}

static int nand_wait(void) {
	uint32_t tmp, t0 = sys_timer_ms();
	int ret;
	do tmp = NAND_CR(0x10) & 9 << 24;
	while (!tmp && sys_timer_ms() - t0 < 5000);
	ret = 0;
	if (tmp != 1 << 24) {
		NAND_CR(0) = 2;
		ret = tmp ? 5 : 2;
	}
	nand_clear();
	return ret;
}

static void nand_set_cmd(const uint16_t *p) {
	uint32_t addr = NAND_BASE + 0x220;
	int end = nand_type == 3 ? 0xf000 : 0xff;
	int a, b;
	do {
		a = *p++;
		if (a == end) { MEM4(addr) = a; break; }
		b = *p++;
		MEM4(addr) = a | b << 16;
		addr += 4;
	} while (b != end);
}

static int nand_run_cmd(const uint16_t *p) {
	nand_set_cmd(p);
	nand_clear();
	NAND_CR(0) = 1;
	return nand_wait();
}

static int nand_reset(void) {
	if (nand_type == 3) {
		NAND_CR(0x14) = 0x3a493146;
		NAND_CR(0x18) = 0x192a0000;
		NAND_CR(0x34) = 0x81000000;
		NAND_CR(0x38) = 0x3000c;
		NAND_CR(0xb0) = 0x1004;
		NAND_CR(0xb4) = 0x1004;
		NAND_CR(0xb8) = 0x4013;
		NAND_CR(0xbc) = 0x400010;
		NAND_CR(0xdc) = 6;
		NAND_CR(0xe0) = 0x100;
		NAND_CR(0xe4) = 0x100;
		NAND_CR(0xe8) = 0xbf;

		NAND_CR(0x180) = 0x680;
		NAND_CR(0x188) = 3;
		NAND_CR(0x12c) = 0x548a;
		NAND_CR(0xec) = 0x40002;

		NAND_CR(0x190) |= nand_cs << 30;
	} else {
		NAND_CR(0x14) = 0x104310c3;
		NAND_CR(0x18) |= 0x1f;
	}

	NAND_CR(4) = nand_cs << 9 | 2;
	NAND_CR(0xf8) |= 2;
	if (nand_type == 3) {
		static const uint16_t cmd[] = {
			0xff, 0xe000, 0x0f, 0xc0, 0x1000, 0xe001, 0xf000
		};
		NAND_CR(8) = 0x3000;
		nand_set_cmd(cmd);
	} else {
		static const uint16_t cmd[] = {
			0xffcd, 0xb0, 0xff
		};
		nand_set_cmd(cmd);
	}
	nand_clear();
	NAND_CR(0) = 1;
	return nand_wait();
}

static int nand_readid(uint8_t *res) {
	const uint16_t *cmd;
	int ret;
	NAND_CR(4) = nand_cs << 9 | 2;
	NAND_CR(0xf8) |= 2;
	if (nand_type == 3) {
		static const uint16_t cmd3[] = {
			0x9f, 0x00, 0x1000, 0x1000, 0xe000, 0xf000
		};
		NAND_CR(8) = 0x3000;
		cmd = cmd3;
	} else {
		static const uint16_t cmd0[] = {
			0x90cd, 0xa0, 0x7dd, 0xff
		};
		cmd = cmd0;
	}
	ret = nand_run_cmd(cmd);
	if (ret) return ret;

	if (nand_type == 3) {
		uint32_t tmp = NAND_CR(0x19c);
		res[0] = tmp;
		res[1] = tmp >> 8;
	} else {
		*(uint32_t*)res = NAND_CR(0x40);
		*(uint32_t*)(res + 4) = NAND_CR(0x44);
	}
	return 0;
}

// The functions below have not been tested.

__attribute__((unused))
static int nand_checkstatus(void) {
	const uint16_t *cmd;
	int ret;
	NAND_CR(4) = /* nand_cs << 9 | */ 0x8002;
	//NAND_CR(0xf8) |= 2;
	NAND_CR(8) = nand_type << 12;
	if (nand_type == 3) {
		static const uint16_t cmd3[] = {
			0x0f, 0xc0, 0x1000, 0xe000, 0xf000
		};
		cmd = cmd3;
	} else {
		static const uint16_t cmd0[] = {
			0x70cd, 0xdd, 0xff
		};
		cmd = cmd0;
	}
	ret = nand_run_cmd(cmd);
	if (ret) return ret;
	if (nand_type == 3) {
		uint32_t tmp = NAND_CR(0x19c);
		// ECCS1, ECCS0, P-FAIL, E-FAIL, WEL, OIP
		if (tmp & 0x0d) return 5;
		if (tmp & 0x20) return 3;
	} else {
		uint32_t tmp = NAND_CR(0x40);
		if (tmp & 1) return 5; // Chip Status 1
		if (!(tmp & 0x40)) return 6; // Data Cache Busy
		if (!(tmp & 0x80)) return 7; // Write Protect
	}
	return 0;
}

__attribute__((unused))
static int nand_getfeature(int addr, uint32_t *res) {
	const uint16_t *cmd;
	int ret;
	NAND_CR(4) = /* nand_cs << 9 | */ 2;
	NAND_CR(0xf8) = 2;
	NAND_CR(8) = nand_type << 12;
	if (nand_type == 3) {
		static uint16_t cmd3[] = {
			0x0f, 0x00, 0x1000, 0xe000, 0xf000
		};
		((uint8_t*)&cmd3[1])[0] = addr;
		cmd = cmd3;
	} else {
		static uint16_t cmd0[] = {
			// 0xefcd, 0xa0, 0x7de, 0xb0, 0xff // orig, this is "setfeature"
			0xeecd, 0xa0, 0x7dd, 0xff
		};
		((uint8_t*)&cmd0[1])[1] = addr;
		//NAND_CR(0x220 + 0x3c) = (uint32_t)res; // nonsense
		cmd = cmd0;
	}
	ret = nand_run_cmd(cmd);
	if (!ret) {
		uint32_t a, tmp; 
		if (nand_type == 3) a = NAND_CR(0x19c);
		else {
			a = tmp = NAND_CR(0x40);
			if (nand_type) {
				a &= 0xff;
				a |= (tmp & 0xff0000) >> 8;
				tmp = NAND_CR(0x44);
				a |= (tmp & 0xff) << 16;
				a |= (tmp & 0xff0000) << 8;
			}
		}
		*res = a;
	}
	return ret;
}

__attribute__((unused))
static int nand_setfeature(int addr, int val) {
	const uint16_t *cmd;
	NAND_CR(4) = /* nand_cs << 9 | */ 2;
	NAND_CR(0xf8) = 2;
	NAND_CR(8) = nand_type << 12;
	if (nand_type == 3) {
		static uint16_t cmd3[] = {
			0x1f, 0x00, 0x00, 0xe000, 0xf000
		};
		((uint8_t*)&cmd3[1])[0] = addr;
		((uint8_t*)&cmd3[2])[0] = val;
		cmd = cmd3;
	} else {
		static uint16_t cmd0[] = {
			0xefcd, 0xa0, 0x7de, 0xb0, 0xff
		};
		((uint8_t*)&cmd0[1])[1] = addr;
		if (nand_type) {
			uint32_t tmp;
			tmp = (val & 0xff) | ((val << 8) & 0xff0000);
			NAND_CR(0x220 + 0x3c) = tmp | tmp << 8;
			tmp = ((val >> 16) & 0xff) | ((val >> 8) & 0xff0000);
			NAND_CR(0x220 + 0x38) = tmp | tmp << 8;
		} else {
			NAND_CR(0x220 + 0x3c) = val;
		}
		cmd = cmd0;
	}
	return nand_run_cmd(cmd);
}

