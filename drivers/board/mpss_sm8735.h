/*
 * SM8735 (Onyx) MPSS modem bring-up (mpss=1 / cell=1) with read-only UFS FAT firmware loader.
 * Included by drivers/board/adsp.c.
 *
 * Reads modem_dtb.mdt, modem.mdt/.bNN (~75 MB) and ipa_fws.mdt/.bNN directly from the phone's
 * read-only UFS partitions ("modemfirmware", "modem") via hakios_ufs_read_partition(), assigns
 * DSM memory (0x84a00000, 0x3700000) to MSS_MSA, votes cx.lvl/mss.lvl + AOP load_state, boots
 * modem_dtb (PAS 0x26) + modem (PAS 4), waits for SMP2P READY, and hands off to hakios_mpss_attach().
 */
#ifndef HAKIOS_MPSS_SM8735_H
#define HAKIOS_MPSS_SM8735_H

extern int hakios_ufs_read_partition(const char *name, uint64_t offset, uint8_t *dst, uint64_t len, uint64_t *bytes);
extern void hakios_mpss_attach(void);
extern void hakios_mpss_ipa55_smmu(void);
extern void hakios_mpss_ipa55_prepare(void);
extern void hakios_mpss_ipa55_faults(const char *when);
extern bool hakios_ipa_data_setup55(void);
extern void hakios_cell_attach(void);

/* Call-audio hooks are implemented in adsp_spf_voice.h */

volatile int hakios_mpss_state;         /* 0 not yet, 1 up (READY), -1 failed */
static volatile bool mpss_sm8735_tz_over;

/* ---- Read-only FAT16/FAT32 reader over UFS partitions ("modemfirmware", "modem") for /image/<name> ---- */

struct mpss_ufs_fat_vol {
	const char *part;
	bool probed, ok, is_fat32;
	uint32_t bps, spc, cluster_bytes, fat_off, fat_bytes, root_off, root_entries, data_off, root_clus, max_clus;
	uint8_t *fat;
	uint8_t *img_dir;
	uint32_t img_dir_bytes;
};

static struct mpss_ufs_fat_vol mpss_fat_vols[2] = {
	{ .part = "modemfirmware" },
	{ .part = "modem" },
};

static inline uint16_t
mpss_fat_le16(const uint8_t *p)
{
	return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t
mpss_fat_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline char
mpss_fat_lower(char c)
{
	return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static bool
mpss_fat_eq_ci(const char *a, const char *b)
{
	while (*a && *b) {
		if (mpss_fat_lower(*a++) != mpss_fat_lower(*b++)) {
			return false;
		}
	}
	return *a == 0 && *b == 0;
}

static uint32_t
mpss_fat_next_clus(const struct mpss_ufs_fat_vol *v, uint32_t clus)
{
	if (clus < 2 || clus >= v->max_clus) {
		return 0x0fffffffu;
	}
	if (v->is_fat32) {
		uint32_t off = clus * 4u;
		if (off + 4u > v->fat_bytes) {
			return 0x0fffffffu;
		}
		uint32_t next = mpss_fat_le32(v->fat + off) & 0x0fffffffu;
		return next >= 0x0ffffff8u ? 0x0fffffffu : next;
	} else {
		uint32_t off = clus * 2u;
		if (off + 2u > v->fat_bytes) {
			return 0x0fffffffu;
		}
		uint32_t next = mpss_fat_le16(v->fat + off);
		return next >= 0xfff8u ? 0x0fffffffu : next;
	}
}

static uint8_t *
mpss_fat_read_chain(const struct mpss_ufs_fat_vol *v, uint32_t start_clus, uint32_t wanted_bytes, uint32_t *got_bytes)
{
	uint32_t total = 0, clus = start_clus, max_chain = 65536u;
	uint8_t *buf;

	if (start_clus < 2 || start_clus >= v->max_clus || v->cluster_bytes == 0) {
		return NULL;
	}
	if (wanted_bytes == 0) {
		while (clus >= 2 && clus < v->max_clus && max_chain-- > 0) {
			total += v->cluster_bytes;
			if (total > (4u << 20)) {
				break;
			}
			clus = mpss_fat_next_clus(v, clus);
		}
		wanted_bytes = total;
	}
	if (wanted_bytes == 0 || wanted_bytes > (96u << 20)) {
		return NULL;
	}
	buf = kalloc_data(wanted_bytes, Z_WAITOK);
	if (buf == NULL) {
		return NULL;
	}
	uint32_t pos = 0;
	clus = start_clus;
	while (pos < wanted_bytes && clus >= 2 && clus < v->max_clus) {
		uint32_t run_start = clus, run_cnt = 1;
		while (pos + run_cnt * v->cluster_bytes < wanted_bytes && run_cnt * v->cluster_bytes < (1u << 20)) {
			uint32_t nxt = mpss_fat_next_clus(v, clus);
			if (nxt != clus + 1) {
				break;
			}
			clus = nxt;
			run_cnt++;
		}
		uint32_t chunk = run_cnt * v->cluster_bytes;
		if (chunk > wanted_bytes - pos) {
			chunk = wanted_bytes - pos;
		}
		uint64_t off = (uint64_t)v->data_off + (uint64_t)(run_start - 2u) * v->cluster_bytes;
		if (hakios_ufs_read_partition(v->part, off, buf + pos, chunk, NULL) != 0) {
			kfree_data(buf, wanted_bytes);
			return NULL;
		}
		pos += chunk;
		clus = mpss_fat_next_clus(v, clus);
	}
	if (pos < wanted_bytes) {
		kfree_data(buf, wanted_bytes);
		return NULL;
	}
	if (got_bytes != NULL) {
		*got_bytes = wanted_bytes;
	}
	return buf;
}

static bool
mpss_fat_dir_find(const uint8_t *dir, uint32_t dir_bytes, const char *target, bool want_dir,
    uint32_t *clus_out, uint32_t *size_out)
{
	char lfn[260];
	bool have_lfn = false;

	bzero(lfn, sizeof(lfn));
	for (uint32_t off = 0; off + 32u <= dir_bytes; off += 32u) {
		const uint8_t *e = dir + off;
		if (e[0] == 0x00) {
			break;
		}
		if (e[0] == 0xe5) {
			have_lfn = false;
			continue;
		}
		if (e[11] == 0x0f) {
			uint32_t seq = e[0] & 0x1fu;
			if (e[0] & 0x40u) {
				bzero(lfn, sizeof(lfn));
			}
			if (seq >= 1 && seq <= 20) {
				static const uint8_t pos[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
				uint32_t base = (seq - 1u) * 13u;
				for (unsigned k = 0; k < 13 && base + k < sizeof(lfn) - 1; k++) {
					uint16_t ch = mpss_fat_le16(e + pos[k]);
					if (ch == 0x0000 || ch == 0xffff) {
						lfn[base + k] = 0;
						break;
					}
					lfn[base + k] = (ch < 0x80) ? (char)ch : '?';
				}
				have_lfn = true;
			}
			continue;
		}
		if (e[11] & 0x08) {
			have_lfn = false;
			continue;
		}
		bool is_dir = (e[11] & 0x10) != 0;
		char sname[16];
		unsigned n = 0;
		for (unsigned i = 0; i < 8 && e[i] != ' '; i++) {
			sname[n++] = (char)e[i];
		}
		if (e[8] != ' ') {
			sname[n++] = '.';
			for (unsigned i = 8; i < 11 && e[i] != ' '; i++) {
				sname[n++] = (char)e[i];
			}
		}
		sname[n] = 0;
		bool match = (is_dir == want_dir) && (mpss_fat_eq_ci(sname, target) || (have_lfn && mpss_fat_eq_ci(lfn, target)));
		have_lfn = false;
		if (match) {
			*clus_out = (uint32_t)mpss_fat_le16(e + 26) | ((uint32_t)mpss_fat_le16(e + 20) << 16);
			*size_out = mpss_fat_le32(e + 28);
			return true;
		}
	}
	return false;
}

static bool
mpss_ufs_fat_mount(struct mpss_ufs_fat_vol *v)
{
	uint8_t bpb[512];
	uint64_t part_bytes = 0;

	if (v->probed) {
		return v->ok;
	}
	int err = hakios_ufs_read_partition(v->part, 0, bpb, sizeof(bpb), &part_bytes);
	if (err == ENXIO) {
		return false;
	}
	v->probed = true;
	if (err != 0 || part_bytes < 65536 || bpb[510] != 0x55 || bpb[511] != 0xaa) {
		return false;
	}
	uint32_t bps = mpss_fat_le16(bpb + 11);
	uint32_t spc = bpb[13];
	uint32_t rsvd = mpss_fat_le16(bpb + 14);
	uint32_t nfats = bpb[16];
	uint32_t root_ent = mpss_fat_le16(bpb + 17);
	uint32_t fatsz16 = mpss_fat_le16(bpb + 22);
	uint32_t fatsz32 = mpss_fat_le32(bpb + 36);
	uint32_t fatsz = fatsz16 != 0 ? fatsz16 : fatsz32;
	if (bps < 512 || bps > 4096 || (bps & (bps - 1)) != 0 || spc == 0 || nfats == 0 || fatsz == 0) {
		return false;
	}
	v->bps = bps;
	v->spc = spc;
	v->cluster_bytes = bps * spc;
	v->is_fat32 = (fatsz16 == 0);
	v->fat_off = rsvd * bps;
	v->fat_bytes = fatsz * bps;
	if (v->fat_bytes > (8u << 20)) {
		return false;
	}
	v->root_entries = root_ent;
	uint32_t root_dir_secs = (root_ent * 32u + bps - 1u) / bps;
	v->root_off = (rsvd + nfats * fatsz) * bps;
	v->data_off = (rsvd + nfats * fatsz + root_dir_secs) * bps;
	v->root_clus = v->is_fat32 ? mpss_fat_le32(bpb + 44) : 0;
	v->max_clus = v->is_fat32 ? (v->fat_bytes / 4u) : (v->fat_bytes / 2u);
	v->fat = kalloc_data(v->fat_bytes, Z_WAITOK);
	if (v->fat == NULL || hakios_ufs_read_partition(v->part, v->fat_off, v->fat, v->fat_bytes, NULL) != 0) {
		if (v->fat != NULL) {
			kfree_data(v->fat, v->fat_bytes);
			v->fat = NULL;
		}
		return false;
	}
	uint8_t *root_buf = NULL;
	uint32_t root_bytes = 0;
	if (v->is_fat32) {
		root_buf = mpss_fat_read_chain(v, v->root_clus, 0, &root_bytes);
	} else {
		root_bytes = root_dir_secs * bps;
		root_buf = root_bytes ? kalloc_data(root_bytes, Z_WAITOK) : NULL;
		if (root_buf != NULL && hakios_ufs_read_partition(v->part, v->root_off, root_buf, root_bytes, NULL) != 0) {
			kfree_data(root_buf, root_bytes);
			root_buf = NULL;
		}
	}
	if (root_buf == NULL) {
		return false;
	}
	uint32_t img_clus = 0, img_sz = 0;
	bool found_img = mpss_fat_dir_find(root_buf, root_bytes, "image", true, &img_clus, &img_sz);
	kfree_data(root_buf, root_bytes);
	if (!found_img) {
		return false;
	}
	v->img_dir = mpss_fat_read_chain(v, img_clus, 0, &v->img_dir_bytes);
	if (v->img_dir == NULL) {
		return false;
	}
	v->ok = true;
	tell("mpss: UFS %s: mounted %s (%u B/sec, %u B/clus, /image %u B)\n",
	    v->part, v->is_fat32 ? "FAT32" : "FAT16", v->bps, v->cluster_bytes, v->img_dir_bytes);
	return true;
}

static LCK_MTX_DECLARE(mpss_fat_lock, &adsp_lock_group);

static const uint8_t *
mpss_ufs_fat_walk_vol(struct mpss_ufs_fat_vol *v, const char *relpath, uint64_t *size_out)
{
	const uint8_t *cur_dir;
	uint32_t cur_bytes;
	uint8_t *owned_dir = NULL;
	const char *p = relpath;

	if (!mpss_ufs_fat_mount(v)) {
		return NULL;
	}
	cur_dir = v->img_dir;
	cur_bytes = v->img_dir_bytes;
	while (*p == '/') {
		p++;
	}
	if (strncmp(p, "image/", 6) == 0) {
		p += 6;
	}
	while (*p != 0) {
		char comp[260];
		unsigned n = 0;
		while (*p != 0 && *p != '/' && n < sizeof(comp) - 1) {
			comp[n++] = *p++;
		}
		comp[n] = 0;
		while (*p == '/') {
			p++;
		}
		if (n == 0) {
			break;
		}
		bool want_dir = (*p != 0);
		uint32_t clus = 0, fsize = 0, got = 0;
		if (!mpss_fat_dir_find(cur_dir, cur_bytes, comp, want_dir, &clus, &fsize)) {
			if (owned_dir != NULL) {
				kfree_data(owned_dir, cur_bytes);
			}
			return NULL;
		}
		if (want_dir) {
			uint8_t *next_dir = mpss_fat_read_chain(v, clus, 0, &got);
			if (owned_dir != NULL) {
				kfree_data(owned_dir, cur_bytes);
			}
			if (next_dir == NULL) {
				return NULL;
			}
			owned_dir = next_dir;
			cur_dir = next_dir;
			cur_bytes = got;
		} else {
			if (owned_dir != NULL) {
				kfree_data(owned_dir, cur_bytes);
				owned_dir = NULL;
			}
			if (fsize == 0) {
				return NULL;
			}
			uint8_t *buf = mpss_fat_read_chain(v, clus, fsize, &got);
			if (buf != NULL) {
				*size_out = got;
				return buf;
			}
			return NULL;
		}
	}
	if (owned_dir != NULL) {
		kfree_data(owned_dir, cur_bytes);
	}
	return NULL;
}

const uint8_t *hakios_ufs_modem_file(const char *relpath, uint64_t *size_out);
const uint8_t *
hakios_ufs_modem_file(const char *relpath, uint64_t *size_out)
{
	const uint8_t *res = NULL;

	lck_mtx_lock(&mpss_fat_lock);
	for (unsigned i = 0; i < 2; i++) {
		res = mpss_ufs_fat_walk_vol(&mpss_fat_vols[i], relpath, size_out);
		if (res != NULL) {
			break;
		}
	}
	lck_mtx_unlock(&mpss_fat_lock);
	return res;
}

static uint8_t *
mpss_ufs_fat_read(const char *name, uint64_t *size_out)
{
	return __DECONST(uint8_t *, hakios_ufs_modem_file(name, size_out));
}

/* ---- SM8735 MPSS boot sequence -------------------------------------------------------------------- */

#define MPSS_SM8735_PAS                 4u
#define MPSS_SM8735_DTB_PAS             0x26u
#define MPSS_SM8735_IPA_PAS             15u
#define MPSS_SM8735_MEM                 0x88100000ull
#define MPSS_SM8735_MEM_SIZE            0x0cd00000ull
#define MPSS_SM8735_DTB_MEM             0x94e00000ull
#define MPSS_SM8735_DTB_SIZE            0x00080000ull
#define MPSS_SM8735_IPA_MEM             0x94e80000ull
#define MPSS_SM8735_IPA_SIZE            0x00010000ull
#define MPSS_SMEM_HOST                  1u
#define MPSS_IPCC_CLIENT                2u
#define MPSS_ITEM_SMP2P                 435u
#define MPSS_ITEM_SMP2P_OURS            428u
#define MPSS_SCM_ASSIGN_MEM             SCM_CALL(0x0c, 0x16)

static uint32_t
mpss_smem_item(uint32_t item, uint32_t *size)
{
	static struct smem_item found[256];
	static const uint16_t hosts[2][2] = { { SMEM_US, MPSS_SMEM_HOST }, { SMEM_GLOBAL, SMEM_GLOBAL } };

	for (unsigned h = 0; h < 2; h++) {
		uint32_t cacheline = 0, partition_size = 0;
		uint32_t partition = smem_partition(hosts[h][0], hosts[h][1], &cacheline, &partition_size);
		unsigned count = partition ? smem_items(partition, cacheline, found, 256) : 0;

		for (unsigned i = 0; i < count && i < 256; i++) {
			if (found[i].item == item) {
				*size = found[i].size;
				return found[i].offset;
			}
		}
	}
	return 0;
}

static bool
mpss_smem_alloc_item(uint32_t partition, uint32_t item_id, uint32_t raw_size)
{
	struct smem_partition header;
	struct smem_entry entry;
	const uint32_t item_size = (raw_size + 7u) & ~7u;
	const uint32_t need_bytes = (uint32_t)sizeof(entry) + item_size;
	uint32_t owner = ~0u, at;
	bool made = false;

	lck_mtx_lock(&hakios_smem_alloc_lock);
	need(&smem_lock);
	for (uint32_t ms = 0; ms <= 1000; ms++) {
		wr(smem_lock.base + LOCK_OWNER, LOCK_US);
		owner = rd(smem_lock.base + LOCK_OWNER);
		if (owner == LOCK_US) {
			break;
		}
		sleep_ms(1);
	}
	if (owner != LOCK_US) {
		lck_mtx_unlock(&hakios_smem_alloc_lock);
		return false;
	}
	if (!smem_peek(partition, &header, sizeof(header)) || header.free_uncached > header.free_cached ||
	    header.free_cached > header.size) {
		goto out;
	}
	for (at = sizeof(header); at < header.free_uncached;) {
		if (!smem_peek(partition + at, &entry, sizeof(entry)) || entry.canary != SMEM_CANARY ||
		    entry.item == item_id || entry.size > header.size) {
			break;
		}
		at += (uint32_t)sizeof(entry) + entry.padding_header + entry.size;
	}
	if (at != header.free_uncached || at + need_bytes > header.free_cached) {
		goto out;
	}
	smem_poke(partition + at, SMEM_CANARY | (item_id << 16));
	smem_poke(partition + at + 4, item_size);
	smem_poke(partition + at + 8, item_size - raw_size);
	smem_poke(partition + at + 12, 0);
	hakios_barrier();
	smem_poke(partition + __offsetof(struct smem_partition, free_uncached), at + need_bytes);
	hakios_barrier();
	made = true;
out:
	wr(smem_lock.base + LOCK_OWNER, 0);
	lck_mtx_unlock(&hakios_smem_alloc_lock);
	return made;
}

static bool
mpss_sm8735_assign(uint64_t address, uint64_t size)
{
	vm_offset_t page = 0;
	uint64_t answer = ~0ull, base;
	int result;

	if (kmem_alloc(kernel_map, &page, PAGE_SIZE, KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		return false;
	}
	base = kvtophys(page);
	*(uint32_t *)(page + 0) = 3;            /* src: HLOS */
	*(uint64_t *)(page + 64) = address;
	*(uint64_t *)(page + 72) = size;
	*(uint32_t *)(page + 128) = 0xf;        /* dest: MSS_MSA, RW */
	*(uint32_t *)(page + 132) = 6;
	*(uint64_t *)(page + 192) = 4;
	*(uint64_t *)(page + 200) = base + 128;
	*(uint64_t *)(page + 208) = 24;
	*(uint64_t *)(page + 216) = 0;
	flush_dcache64((addr64_t)page, PAGE_SIZE, FALSE);
	hakios_barrier();
	result = hakios_scm_call_x5(MPSS_SCM_ASSIGN_MEM | SCM_64 | SCM_SIP, 0x1117, base + 64, 16, base, base + 192, &answer);
	tell("mpss: assign %#llx (%#llx B) -> %d (%#llx)\n", address, size, result, answer);
	kmem_free(kernel_map, page, PAGE_SIZE);
	return result == 0;
}

static bool
mpss_sm8735_rails(uint32_t cx_lvl, uint32_t mx_lvl, uint32_t mss_lvl)
{
	const struct hakios_board *b = hakios_board();
	const struct cmd_db_header *db = (const struct cmd_db_header *)ml_io_map_wcomb(b->rpmh.cmd_db, CMD_DB_SIZE);
	uint16_t cx_lvls[16], mx_lvls[16], mss_lvls[16];
	unsigned cx_cnt = 0, mx_cnt = 0, mss_cnt = 0;
	uint32_t addrs[3], data[3] = { 0, 0, 0 };
	unsigned n = 0;
	const char *err;

	if (!hakios_cmd_db_valid(db)) {
		return false;
	}
	uint32_t a_cx = hakios_cmd_db_levels(db, CMD_DB_SIZE, "cx.lvl", cx_lvls, 16, &cx_cnt);
	uint32_t a_mx = hakios_cmd_db_levels(db, CMD_DB_SIZE, "mx.lvl", mx_lvls, 16, &mx_cnt);
	uint32_t a_mss = hakios_cmd_db_levels(db, CMD_DB_SIZE, "mss.lvl", mss_lvls, 16, &mss_cnt);
	if (a_cx == 0 || a_mss == 0 || cx_cnt == 0 || mss_cnt == 0) {
		return false;
	}
	addrs[n] = a_cx;
	for (unsigned i = 0; i < cx_cnt; i++) {
		data[n] = i;
		if (cx_lvls[i] >= cx_lvl) {
			break;
		}
	}
	n++;
	if (a_mx != 0 && mx_cnt != 0) {
		addrs[n] = a_mx;
		for (unsigned i = 0; i < mx_cnt; i++) {
			data[n] = i;
			if (mx_lvls[i] >= mx_lvl) {
				break;
			}
		}
		n++;
	}
	addrs[n] = a_mss;
	for (unsigned i = 0; i < mss_cnt; i++) {
		data[n] = i;
		if (mss_lvls[i] >= mss_lvl) {
			break;
		}
	}
	n++;
	need(&rsc);
	hakios_rpmh_lock();
	err = hakios_rpmh_send_rsc(rsc.base, b->rpmh.tcs_offset, addrs, data, n);
	hakios_rpmh_unlock();
	return err == NULL;
}

static bool
mpss_sm8735_ipa_bcm(void)
{
	const struct hakios_board *b = hakios_board();
	const struct cmd_db_header *db = (const struct cmd_db_header *)ml_io_map_wcomb(b->rpmh.cmd_db, CMD_DB_SIZE);
	const struct cmd_db_entry *e0, *e1;
	uint32_t addrs[2], data[2];
	const char *err;

	if (!hakios_cmd_db_valid(db)) {
		return false;
	}
	e0 = hakios_cmd_db_find(db, CMD_DB_SIZE, "IP0", CMD_DB_BCM, NULL);
	e1 = hakios_cmd_db_find(db, CMD_DB_SIZE, "SN3", CMD_DB_BCM, NULL);
	if (e0 == NULL || e1 == NULL) {
		tell("mpss: ipa: BCM IP0/SN3 not found in cmd-db\n");
		return false;
	}
	addrs[0] = e0->address;
	data[0] = (1u << 30) | (1u << 29) | (0u << 14) | 1u;             /* IP0: commit|valid, x=0, y=1 */
	addrs[1] = e1->address;
	data[1] = (1u << 30) | (1u << 29) | (0x400u << 14) | 0x400u;     /* SN3: commit|valid, x=0x400, y=0x400 */
	need(&rsc);
	hakios_rpmh_lock();
	err = hakios_rpmh_send_rsc(rsc.base, b->rpmh.tcs_offset, addrs, data, 2);
	hakios_rpmh_unlock();
	tell("mpss: ipa: BCM IP0/SN3 vote -> %s\n", err == NULL ? "OK" : err);
	return err == NULL;
}

static bool
mpss_sm8735_our_item(void)
{
	uint32_t cacheline = 0, psize = 0, size = 0, item;
	uint32_t partition = smem_partition(SMEM_US, MPSS_SMEM_HOST, &cacheline, &psize);
	uint32_t name[4] = { 0 };

	if (partition == 0) {
		tell("mpss: no SMEM partition for APPS<->MPSS\n");
		return false;
	}
	item = mpss_smem_item(MPSS_ITEM_SMP2P_OURS, &size);
	if (item == 0 && (!mpss_smem_alloc_item(partition, MPSS_ITEM_SMP2P_OURS, sizeof(struct smp2p)) ||
	    (item = mpss_smem_item(MPSS_ITEM_SMP2P_OURS, &size)) == 0)) {
		tell("mpss: failed to create SMP2P item 428\n");
		return false;
	}
	for (uint32_t at = 0; at < sizeof(struct smp2p); at += 4) {
		smem_poke(item + at, 0);
	}
	hakios_barrier();
	smem_poke(item, SMP2P_MAGIC);
	smem_poke(item + SMP2P_AT_PROCESSORS, SMEM_US | (MPSS_SMEM_HOST << 16));
	strlcpy((char *)name, OUR_ENTRY_STOP, sizeof(name));
	for (uint32_t w = 0; w < 4; w++) {
		smem_poke(item + SMP2P_AT_NAME(0) + 4 * w, name[w]);
	}
	smem_poke(item + SMP2P_AT_COUNTS, 16u | (1u << 16));
	smem_poke(item + SMP2P_AT_VERSION, SMP2P_RESTART_ACKS << 8);
	hakios_barrier();
	smem_poke(item + SMP2P_AT_VERSION, (SMP2P_RESTART_ACKS << 8) | SMP2P_VERSION);
	hakios_barrier();
	need(&ipcc);
	wr(ipcc.base + IPCC_ENABLE, (MPSS_IPCC_CLIENT << 16) | IPCC_SMP2P);
	wr(ipcc.base + IPCC_ENABLE, (MPSS_IPCC_CLIENT << 16) | IPCC_GLINK);
	wr(ipcc.base + IPCC_SEND, (MPSS_IPCC_CLIENT << 16) | IPCC_SMP2P);
	return true;
}

static void
mpss_io_copy(vm_offset_t dst, const uint8_t *src, size_t len)
{
	while (len > 0 && (dst & 7u) != 0) {
		*(volatile uint8_t *)dst = *src++;
		dst++;
		len--;
	}
	while (len >= 8u) {
		uint64_t v;
		memcpy(&v, src, 8u);
		*(volatile uint64_t *)dst = v;
		dst += 8u;
		src += 8u;
		len -= 8u;
	}
	while (len > 0) {
		*(volatile uint8_t *)dst = *src++;
		dst++;
		len--;
	}
}

static void
mpss_io_zero(vm_offset_t dst, size_t len)
{
	while (len > 0 && (dst & 7u) != 0) {
		*(volatile uint8_t *)dst = 0;
		dst++;
		len--;
	}
	while (len >= 8u) {
		*(volatile uint64_t *)dst = 0;
		dst += 8u;
		len -= 8u;
	}
	while (len > 0) {
		*(volatile uint8_t *)dst = 0;
		dst++;
		len--;
	}
}

static bool
mpss_sm8735_load_pas(const char *stem, uint32_t pas_id, uint64_t mem_pa, uint64_t mem_size)
{
	char fname[64];
	uint64_t mdt_sz = 0, answer = ~0ull;
	uint8_t *mdt;
	uint32_t nseg;
	uint64_t low = 0, min_pa = ~0ull, max_end = 0;
	vm_offset_t hdr_va = 0;
	int res;

	snprintf(fname, sizeof(fname), "%s.mdt", stem);
	mdt = mpss_ufs_fat_read(fname, &mdt_sz);
	if (mdt == NULL) {
		tell("mpss: %s not found on UFS modemfirmware/modem\n", fname);
		return false;
	}
	nseg = mdt_segment_count(mdt, mdt_sz, 80, 1u << 20);
	if (nseg == 0) {
		kfree_data(mdt, mdt_sz);
		tell("mpss: %s: invalid ELF/MDT\n", fname);
		return false;
	}
	for (uint32_t i = 0; i < nseg; i++) {
		struct elf_segment s;
		mdt_segment(mdt, i, &s);
		if (!mdt_loaded(&s)) {
			continue;
		}
		if (s.paddr < min_pa) {
			min_pa = s.paddr;
		}
		if ((uint64_t)s.paddr + s.memory_size > max_end) {
			max_end = (uint64_t)s.paddr + s.memory_size;
		}
	}
	if (min_pa == ~0ull || max_end - min_pa > mem_size) {
		kfree_data(mdt, mdt_sz);
		tell("mpss: %s: span %#llx exceeds %#llx\n", stem, max_end - min_pa, mem_size);
		return false;
	}
	uint64_t span = ((max_end + 0xfffu) & ~0xfffu) - min_pa;
	if (span > mem_size) {
		span = mem_size;
	}
	if (!PE_parse_boot_argn("lowdma", &low, sizeof(low)) || low == 0) {
		kfree_data(mdt, mdt_sz);
		tell("mpss: no lowdma= for PAS metadata\n");
		return false;
	}
	/*
	 * SM8735 TrustZone refuses any modem/modem_dtb PAS header above 4 GB (returns -3145797 / 0xffcfffbb).
	 * Always copy the header into the loader's lowdma region (< 4 GB), one page per small image.
	 */
	low = (low + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
	uint64_t hdr_pa = low;
	if (mdt_sz > PAGE_SIZE) {
		hdr_pa = low + 0x200000ull;
	} else if (pas_id == MPSS_SM8735_DTB_PAS) {
		hdr_pa = low + PAGE_SIZE;
	} else if (pas_id == MPSS_SM8735_IPA_PAS) {
		hdr_pa = low + 2 * PAGE_SIZE;
	}
	uint64_t hdr_map_sz = (mdt_sz + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
	hdr_va = ml_io_map_wcomb(hdr_pa, (vm_size_t)hdr_map_sz);
	if (hdr_va == 0) {
		kfree_data(mdt, mdt_sz);
		tell("mpss: %s: ml_io_map_wcomb(%#llx) failed\n", stem, hdr_pa);
		return false;
	}
	mpss_io_zero(hdr_va, (size_t)hdr_map_sz);
	mpss_io_copy(hdr_va, mdt, (size_t)mdt_sz);
	__builtin_arm_dsb(0xf);
	res = hakios_scm_call(SCM_PAS_INIT_IMAGE | SCM_64 | SCM_SIP, SCM_VALUE_AND_BUFFER, pas_id, hdr_pa, 0, &answer);
	if (res != 0 || answer != 0) {
		kfree_data(mdt, mdt_sz);
		tell("mpss: %s: PAS_INIT_IMAGE(%#x, %#llx) failed: %d (%#llx)\n", stem, pas_id, hdr_pa, res, answer);
		return false;
	}
	res = hakios_scm_call(SCM_PAS_MEM_SETUP | SCM_64 | SCM_SIP, SCM_THREE_VALUES, pas_id, mem_pa, span, &answer);
	if (res != 0 || answer != 0) {
		kfree_data(mdt, mdt_sz);
		tell("mpss: %s: PAS_MEM_SETUP(%#x) failed: %d (%#llx)\n", stem, pas_id, res, answer);
		return false;
	}
	/* Stream each segment directly into reserved memory */
	for (uint32_t i = 0; i < nseg; i++) {
		struct elf_segment s;
		mdt_segment(mdt, i, &s);
		if (!mdt_loaded(&s)) {
			continue;
		}
		uint64_t dst_pa = mem_pa + ((uint64_t)s.paddr - min_pa);
		vm_offset_t dst_va = ml_io_map_wcomb(dst_pa, (vm_size_t)s.memory_size);
		if (s.file_size > 0) {
			uint64_t bsz = 0;
			snprintf(fname, sizeof(fname), "%s.b%02u", stem, i);
			uint8_t *segdata = mpss_ufs_fat_read(fname, &bsz);
			if (segdata == NULL || bsz < s.file_size) {
				if (segdata != NULL) {
					kfree_data(segdata, bsz);
				}
				kfree_data(mdt, mdt_sz);
				tell("mpss: %s: missing %s\n", stem, fname);
				return false;
			}
			mpss_io_copy(dst_va, segdata, (size_t)s.file_size);
			kfree_data(segdata, bsz);
		}
		if (s.memory_size > s.file_size) {
			mpss_io_zero(dst_va + s.file_size, (size_t)(s.memory_size - s.file_size));
		}
		__builtin_arm_dsb(0xf);
	}
	kfree_data(mdt, mdt_sz);
	hakios_barrier();
	res = hakios_scm_call(SCM_PAS_AUTH_AND_RESET | SCM_64 | SCM_SIP, SCM_ONE_VALUE, pas_id, 0, 0, &answer);
	tell("mpss: %s: PAS_AUTH_AND_RESET(%#x) -> %d (%#llx)\n", stem, pas_id, res, answer);
	return res == 0 && answer == 0;
}

static void
mpss_sm8735_thread(__unused void *arg, __unused wait_result_t w)
{
	uint32_t size = 0, at = 0, last = ~0u;
	uint64_t began;

	/*
	 * Serialize TrustZone PAS and AOP mailbox access:
	 *   1) Wi-Fi brings up PAS 6 and opens AOP during t = 0..15 s.
	 *   2) ADSP waits 30 s and brings up PAS 1 / WCD9378 during t = 30..40 s.
	 * Wait for both Wi-Fi and ADSP to finish before MPSS touches TrustZone/AOP!
	 */
	if (last_step != 0) {
		tell("mpss: waiting for Wi-Fi and ADSP step 10 before starting SM8735 modem\n");
		for (unsigned s = 0; s < 75 && !adsp_step7_done; s++) {
			sleep_ms(1000);
		}
		sleep_ms(500);
	} else {
		sleep_ms(20000);
	}

	/* Wait up to 45 s for UFS partitions to become readable */
	for (unsigned s = 0; s < 45; s++) {
		uint64_t dummy = 0;
		uint8_t *probe = mpss_ufs_fat_read("modem.mdt", &dummy);
		if (probe != NULL) {
			kfree_data(probe, dummy);
			break;
		}
		sleep_ms(1000);
	}
	if (mpss_smem_item(MPSS_ITEM_SMP2P, &size) != 0) {
		tell("mpss: SMP2P item 435 already present; skipping re-boot\n");
		hakios_mpss_state = -1;
		mpss_sm8735_tz_over = true;
		thread_terminate(current_thread());
		return;
	}
	tell("mpss: SM8735 booting modem (mpss=1 / cell=1)\n");
	(void)mpss_sm8735_assign(0x84a00000ull, 0x3700000ull);
	if (!mpss_sm8735_rails(384, 384, 320)) {
		tell("mpss: rails(384, 384, 320) FAILED\n");
	}
	if (!mailbox_send("{class: image, res: load_state, name: modem, val: on}")) {
		sleep_ms(100);
		if (!mailbox_send("{class: image, res: load_state, name: modem, val: on}")) {
			tell("mpss: AOP load_state modem=on FAILED\n");
		}
	}
	(void)mpss_sm8735_our_item();
	if (option("mpss_ipa") || option("cell_data")) {
		(void)mpss_sm8735_ipa_bcm();
		if (!option("mpss_ipa_smmu_off")) {
			hakios_mpss_ipa55_smmu();
		}
		if (mpss_sm8735_load_pas("ipa_fws", MPSS_SM8735_IPA_PAS, MPSS_SM8735_IPA_MEM, MPSS_SM8735_IPA_SIZE)) {
			hakios_mpss_ipa55_prepare();
			hakios_mpss_ipa55_faults("after v5.5 setup");
			if (!option("mpss_ipa_nodata") && hakios_ipa_data_setup55()) {
				hakios_cell_attach();
			}
			hakios_mpss_ipa55_faults("after data path");
		}
	}
	for (unsigned attempt = 1; attempt <= 5; attempt++) {
		if (attempt > 1) {
			uint64_t ans1 = ~0ull, ans2 = ~0ull;
			uint32_t sfr_sz = 0, sfr_at = mpss_smem_item(417u, &sfr_sz);
			if (sfr_at != 0 && sfr_sz > 0) {
				char sfr[128] = { 0 };
				uint32_t n = sfr_sz < sizeof(sfr) - 1 ? sfr_sz : (uint32_t)(sizeof(sfr) - 1);
				if (smem_peek(sfr_at, sfr, n) && sfr[0] != 0) {
					tell("mpss: SFR(417): %.120s\n", sfr);
				}
			}
			tell("mpss: no READY after 10 s (item435=%#x): retrying SM8735 modem boot (attempt %u/5)\n", at, attempt);
			(void)hakios_scm_call(SCM_PAS_SHUTDOWN | SCM_64 | SCM_SIP, SCM_ONE_VALUE, MPSS_SM8735_PAS, 0, 0, &ans1);
			(void)hakios_scm_call(SCM_PAS_SHUTDOWN | SCM_64 | SCM_SIP, SCM_ONE_VALUE, MPSS_SM8735_DTB_PAS, 0, 0, &ans2);
			(void)mailbox_send("{class: image, res: load_state, name: modem, val: off}");
			sleep_ms(800);
			(void)mpss_sm8735_assign(0x84a00000ull, 0x3700000ull);
			(void)mpss_sm8735_rails(384, 384, 320);
			(void)mailbox_send("{class: image, res: load_state, name: modem, val: on}");
			(void)mpss_sm8735_our_item();
			at = 0;
		}
		if (!mpss_sm8735_load_pas("modem_dtb", MPSS_SM8735_DTB_PAS, MPSS_SM8735_DTB_MEM, MPSS_SM8735_DTB_SIZE) ||
		    !mpss_sm8735_load_pas("modem", MPSS_SM8735_PAS, MPSS_SM8735_MEM, MPSS_SM8735_MEM_SIZE)) {
			tell("mpss: SM8735 modem failed to start (attempt %u/5)\n", attempt);
			continue;
		}
		mpss_sm8735_tz_over = true;
		began = now_us();
		last = ~0u;
		while (now_us() - began < 10000000ull) {
			struct smp2p words;
			uint32_t state = 0;

			if (at == 0) {
				at = mpss_smem_item(MPSS_ITEM_SMP2P, &size);
			}
			if (at != 0 && smem_peek(at, &words, sizeof(words)) && words.magic == SMP2P_MAGIC) {
				int e = smp2p_entry(&words, "slave-kernel");
				state = e < 0 ? 0 : words.entry[e].value;
			}
			if (state != last) {
				tell("mpss: +%llu ms SMP2P state %#x%s%s\n", (now_us() - began) / 1000, state,
				    (state & 2) ? " READY" : "", (state & 1) ? " FATAL" : "");
				last = state;
			}
			if (state & 1) {
				break;
			}
			if (state & 2) {
				tell("mpss: THE MODEM IS UP (READY after %llu ms, attempt %u)\n",
				    (now_us() - began) / 1000, attempt);
				hakios_mpss_state = 1;
				hakios_mpss_attach();
				thread_terminate(current_thread());
				return;
			}
			sleep_ms(20);
		}
	}
	tell("mpss: no READY from SM8735 modem after 5 attempts\n");
	hakios_mpss_state = -1;
	mpss_sm8735_tz_over = true;
	thread_terminate(current_thread());
}

void hakios_mpss_sm8735_start(void);
void
hakios_mpss_sm8735_start(void)
{
	uint32_t mpss_arg = 0, cell_arg = 0;
	thread_t thread;

	if ((!PE_parse_boot_argn("mpss", &mpss_arg, sizeof(mpss_arg)) || mpss_arg != 1) &&
	    (!PE_parse_boot_argn("cell", &cell_arg, sizeof(cell_arg)) || cell_arg == 0)) {
		return;
	}
	if (hakios_board()->soc == NULL || strcmp(hakios_board()->soc, "sm8735") != 0) {
		return;
	}
	{
		extern void hakios_mpss_early_devs(void);
		hakios_mpss_early_devs();
	}
	mpss_sm8735_active = true;
	if (kernel_thread_start(mpss_sm8735_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
		tell("mpss: SM8735 modem bring-up started (mpss=%u cell=%u)\n", mpss_arg, cell_arg);
	} else {
		mpss_sm8735_active = false;
	}
}

#endif /* HAKIOS_MPSS_SM8735_H */
