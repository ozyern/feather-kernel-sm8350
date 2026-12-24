// SPDX-License-Identifier: GPL-2.0-only
/* Inspect the active checkpoint before orphan cleanup or roll-forward. */
static bool martini_audit_is_inode(struct f2fs_sb_info *sbi,
				   const struct f2fs_nat_block *nat, nid_t start,
				   unsigned int index)
{
	nid_t nid = start + index;

	return nid >= F2FS_ROOT_INO(sbi) && nat->entries[index].block_addr &&
	       le32_to_cpu(nat->entries[index].ino) == nid;
}

int martini_f2fs_audit_checkpoint(struct f2fs_sb_info *sbi)
{
	struct curseg_info *curseg = CURSEG_I(sbi, CURSEG_HOT_DATA);
	struct f2fs_journal *journal = curseg->journal;
	unsigned long deadline = jiffies + 120 * HZ;
	unsigned int read = 0, extra = 0, dedup = 0, fixed = 0, badsize = 0, failed = 0;
	struct f2fs_nat_block *nat;
	struct f2fs_cached_block *entry;
	unsigned int block, i;
	bool complete = false;
	nid_t start, nid;

	if (!martini_has_oplus_dedup(sbi))
		return 0;

	nat = kmalloc(F2FS_BLKSIZE(sbi), GFP_KERNEL);
	if (!nat) {
		pr_notice("MARTINI618 F2FS disk audit allocation failed\n");
		return -ENOMEM;
	}
	pr_notice("MARTINI618 F2FS disk audit scanning\n");
	for (block = 0; block < NM_I(sbi)->nat_blocks; block++) {
		struct blk_plug plug;

		if (time_after(jiffies, deadline))
			goto done;
		if (block % 32 == 0)
			f2fs_ra_meta_caches(sbi, block,
				min_t(unsigned int, 32, NM_I(sbi)->nat_blocks - block),
				META_NAT, false);
		start = block * NAT_ENTRY_PER_BLOCK(sbi);
		entry = f2fs_get_meta_cache(sbi, current_nat_addr(sbi, start));
		if (IS_ERR(entry)) {
			failed++;
			goto done;
		}
		memcpy(nat, cache_address(entry), F2FS_BLKSIZE(sbi));
		f2fs_put_cache(entry, true);

		/* Journal entries supersede even a valid entry in the NAT block. */
		down_read(&curseg->journal_rwsem);
		if (nats_in_cursum(journal) > sbi->nat_journal_entries) {
			up_read(&curseg->journal_rwsem);
			failed++;
			goto done;
		}
		for (i = 0; i < nats_in_cursum(journal); i++) {
			nid = le32_to_cpu(nid_in_journal(journal, i));
			if (nid >= start && nid - start < NAT_ENTRY_PER_BLOCK(sbi))
				nat->entries[nid - start] = nat_in_journal(journal, i);
		}
		up_read(&curseg->journal_rwsem);

		/* Queue reads from one journal-adjusted NAT block before validating it. */
		blk_start_plug(&plug);
		for (i = 0; i < NAT_ENTRY_PER_BLOCK(sbi); i++) {
			if (martini_audit_is_inode(sbi, nat, start, i))
				f2fs_ra_node_cache(sbi, start + i);
		}
		blk_finish_plug(&plug);

		for (i = 0; i < NAT_ENTRY_PER_BLOCK(sbi); i++) {
			const struct f2fs_inode *raw;
			unsigned int size;

			if (time_after(jiffies, deadline))
				goto done;
			if (!martini_audit_is_inode(sbi, nat, start, i))
				continue;
			nid = start + i;
			entry = f2fs_get_inode_cache(sbi, nid);
			if (IS_ERR(entry)) {
				failed++;
				continue;
			}
			read++;
			raw = F2FS_INODE(entry);
			if (raw->i_inline & F2FS_EXTRA_ATTR) {
				size = le16_to_cpu(raw->i_extra_isize);
				if (size == F2FS_OPLUS_EXTRA_ATTR_SIZE) {
					extra++;
					dedup += martini_oplus_has_dedup(raw);
				} else if (size > F2FS_TOTAL_EXTRA_ATTR_SIZE ||
					   size < F2FS_MIN_EXTRA_ATTR_SIZE || size % sizeof(__le32)) {
					badsize++;
				}
				if (size == F2FS_OPLUS_EXTRA_ATTR_SIZE || size == F2FS_TOTAL_EXTRA_ATTR_SIZE)
					fixed += martini_oplus_has_fixed_output(raw);
			}
			f2fs_put_cache(entry, true);
		}
		cond_resched();
	}
	complete = true;
done:
	pr_notice("MARTINI618 F2FS disk audit %s %u/%lld inode48=%u\n",
		  complete ? "done" : "partial", read, valid_inode_count(sbi), extra);
	pr_notice("MARTINI618 F2FS disk layouts dedup=%u fixed=%u bad=%u io=%u\n",
		  dedup, fixed, badsize, failed);
	kfree(nat);
	if (dedup || fixed)
		return -EOPNOTSUPP;
	if (failed)
		return -EIO;
	if (!complete)
		return -ETIMEDOUT;
	if (badsize || read != valid_inode_count(sbi))
		return -EFSCORRUPTED;
	return 0;
}
