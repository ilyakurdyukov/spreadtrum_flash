#include "common.h"
#include "cmd_def.h"
#include "packet.h"
#include "channel.h"
#include "nand.h"

#if WITH_EFUSE
#include "efuse.h"
#endif

static struct {
	uintptr_t start;
	uint32_t size, recv;
} dl_status;

#if WITH_NAND || (!FDL2 && SDRAM_INIT == 2)
// init RAM on demand
static int dram_init(void) {
#if !FDL2 && SDRAM_INIT == 2
	static int done = 0;
	if (!done && sdram_init()) return -1;
	done = 1;
#elif !FDL2 && SDRAM_INIT == 0
	return -1;
#endif
	return 0;
}
#endif

static int data_start(uint8_t *pkt) {
	unsigned len = READ16_BE(pkt + 2);
	uint32_t addr = READ32_BE(pkt + 4);
	uint32_t size = READ32_BE(pkt + 8);

	if (len != 8)
		return BSL_REP_INVALID_CMD;

	dl_status.start = addr;
	dl_status.size = size;
	dl_status.recv = 0;
#if !FDL2 && SDRAM_INIT == 2
	if (addr - 0x80000000 < 64 << 20 && dram_init()) {
		dl_send_ack(BSL_REP_OPERATION_FAILED);
		for (;;);
	}
#endif
	return BSL_REP_ACK;
}

static int data_midst(uint8_t *pkt) {
	unsigned len = READ16_BE(pkt + 2);
	unsigned remain = dl_status.size - dl_status.recv;
	uint32_t addr;
	uint8_t *src = pkt + 4;

	if (len > remain)
		return BSL_REP_DOWN_SIZE_ERROR;

	addr = dl_status.start + dl_status.recv;
	dl_status.recv += len;
	memcpy((uint8_t*)addr, src, len);
	return BSL_REP_ACK;
}

static int data_end(void) {
	uint32_t recv = dl_status.recv;
	uint32_t size = dl_status.size;

	if (size != recv)
		return BSL_REP_DOWN_EARLY_END;
	return BSL_REP_ACK;
}

static int data_exec(void) {
	typedef void (*entry_t)(void);
	uintptr_t start = dl_status.start;

	if (start == ~0u)
		return BSL_REP_INVALID_CMD;

	start += 0x200; // skip DHTB header
	((entry_t)start)();
	return BSL_REP_ACK;
}

static int set_baudrate(uint8_t *pkt) {
	unsigned len = READ16_BE(pkt + 2);
	uint32_t baudrate;

	if (len != 4)
		return BSL_REP_INVALID_CMD;

	baudrate = READ32_BE(pkt + 4);
	dl_channel->open(dl_channel, baudrate);
	return BSL_REP_ACK;
}

static int read_flash(uint8_t *pkt) {
	unsigned len = READ16_BE(pkt + 2);
	uint32_t addr = READ32_BE(pkt + 4);
	uint32_t size = READ32_BE(pkt + 8);
	uint32_t offs = -1;

	if ((len != 8 && len != 12) ||
			size >= MAX_PKT_PAYLOAD)
		return BSL_REP_INVALID_CMD;

	if (len == 12) offs = READ32_BE(pkt + 12);
	if (offs != ~0u) {
#if WITH_NAND
// 0xf0000000 - NAND main area, 0xf0000001 - NAND pages with spare (2048 + 64)
#define NAND_ID 0xf0000000
		if ((addr & ~1u) == NAND_ID) {
			static char msg[] = { "nand: ECC error, page 0x00000000" };
			uint8_t *src; uint32_t bad[4], *p, a, i;

			if (dram_init()) return BSL_REP_OPERATION_FAILED;
			src = nand_read(offs, size, addr & 1, bad);
			if (!src) return BSL_REP_OPERATION_FAILED;

			// one log message per bad page, before the data
			for (p = bad; ~(a = *p); p++) {
				for (i = sizeof(msg) - 2; i >= sizeof(msg) - 9; i--, a >>= 4)
					msg[i] = "0123456789abcdef"[a & 15];
				pkt = dl_send_buf();
				WRITE16_BE(pkt, BSL_REP_LOG);
				WRITE16_BE(pkt + 2, sizeof(msg) - 1);
				memcpy(pkt + 4, msg, sizeof(msg) - 1);
				dl_send_packet(pkt);
			}
			addr = (uintptr_t)src;
		}
#endif
	}

	pkt = dl_send_buf();
	WRITE16_BE(pkt, BSL_REP_READ_FLASH);
	WRITE16_BE(pkt + 2, size);
	memcpy(pkt + 4, (void*)addr, size);
	dl_send_packet(pkt);
	return 0;
}

#if WITH_EFUSE
static int read_efuse(uint8_t *pkt) {
	unsigned len = READ16_BE(pkt + 2);
	unsigned i, n;

	if (len) return BSL_REP_INVALID_CMD;

	pkt = dl_send_buf();
	WRITE16_BE(pkt, BSL_REP_READ_FLASH);

	efuse_init();
	n = EFUSE_MAX;
	for (i = 0; i < n; i++)
		((uint32_t*)(pkt + 4))[i] = efuse_read(i, 0);
	efuse_off();

	WRITE16_BE(pkt + 2, n * 4);
	dl_send_packet(pkt);
	return 0;
}
#endif

static int read_nandid(uint8_t *pkt) {
	unsigned len = READ16_BE(pkt + 2);
	unsigned n;
	uint8_t nand_id[8];

	if (len == 2) {
		if (pkt[4] >> 2 | pkt[5] >> 3)
			return BSL_REP_INVALID_CMD;
		nand_cs = pkt[4];
		nand_type = pkt[5];
	} else if (!len) {
		nand_cs = 0;
		nand_type = (MEM1(0x402e002c) & 3) == 2 ? 3 : 0; // spi / parallel
	} else return BSL_REP_INVALID_CMD;

	pkt = dl_send_buf();
	WRITE16_BE(pkt, BSL_REP_READ_FLASH);

	nand_init();
	if (nand_reset())
		return BSL_REP_OPERATION_FAILED;
	if (nand_readid(nand_id))
		return BSL_REP_OPERATION_FAILED;

	pkt[4] = nand_cs;
	pkt[5] = nand_type;
	n = nand_type == 3 ? 2 : 8;
	memcpy(pkt + 6, nand_id, n);
	WRITE16_BE(pkt + 2, n + 2);
	dl_send_packet(pkt);
	return 0;
}

void dl_main(void) {
	uint8_t *pkt;
#if 0
	static const char version[] = { "Spreadtrum Boot Block version 1.1" };
#else
#if FDL2
#define FDL_NAME "FDL2"
#else
#define FDL_NAME "FDL1"
#endif
	static char version[] = { "Custom " FDL_NAME ": CHIP ID = 0x00000000" };
	{
		uint32_t i = 25, t, a;
		for (t = chip_id; t; t <<= 4) {
			a = t >> 28;
			if (a >= 10) a += 'a' - '0' - 10;
			version[i++] = a + '0';
		}
	}
#endif

	dl_packet_init();
	dl_status.start = ~0;

#if FDL2
	pkt = dl_send_buf();
	WRITE16_BE(pkt, BSL_REP_LOG);
	WRITE16_BE(pkt + 2, sizeof(version));
	memcpy(pkt + 4, version, sizeof(version));
	dl_send_packet(pkt);

	dl_send_ack(BSL_REP_ACK);
#else
	for (;;) {
		int ch = dl_channel->getchar(dl_channel, 1);
		if (ch == HDLC_HEADER) break;
	}

	pkt = dl_send_buf();
	WRITE16_BE(pkt, BSL_REP_VER);
	WRITE16_BE(pkt + 2, sizeof(version));
	memcpy(pkt + 4, version, sizeof(version));
	dl_send_packet(pkt);
#endif

	for (;;) {
		pkt = dl_get_packet();
		int type = READ16_BE(pkt);
		int ret;
		switch (type) {
		case BSL_CMD_CONNECT:
			ret = BSL_REP_ACK;
			break;

		case BSL_CMD_START_DATA:
			ret = data_start(pkt);
			break;

		case BSL_CMD_MIDST_DATA:
			ret = data_midst(pkt);
			break;

		case BSL_CMD_END_DATA:
			ret = data_end();
			break;

		case BSL_CMD_EXEC_DATA:
			ret = data_exec();
			break;

		case BSL_CMD_CHANGE_BAUD:
			ret = set_baudrate(pkt);
			break;

		case BSL_CMD_READ_FLASH:
			ret = read_flash(pkt);
			break;

		case BSL_CMD_OFF_CHG:
			ret = BSL_REP_ACK;
			break;

#if WITH_EFUSE
		case 0x6566: // "ef"
			ret = read_efuse(pkt);
			break;
#endif

		case 0x6e69: // "ni"
			ret = read_nandid(pkt);
			break;

		default:
			ret = BSL_REP_UNKNOWN_CMD;
		}
		if (ret > 0)
			dl_send_ack(ret);
	}
}

