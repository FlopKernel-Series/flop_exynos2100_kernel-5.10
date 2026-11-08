#include <linux/types.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/io.h>
#include <linux/debugfs.h>
#include <linux/uaccess.h>
#include <linux/kobject.h>
#include <linux/mutex.h>
#include <linux/sysfs.h>
#include <soc/samsung/cal-if.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/floppykernel.h>

#include "acpm_dvfs.h"
#include "fvmap.h"
#include "cmucal.h"
#include "vclk.h"
#include "ra.h"

#define FVMAP_SIZE		(SZ_8K)
#define STEP_UV			(6250)

static void *fvmap_base;
void __iomem *sram_fvmap_base;

static DEFINE_MUTEX(percent_margin_lock);
static int init_margin_table[MAX_MARGIN_ID];
static int percent_margin_table[MAX_MARGIN_ID];

static int margin_mif;
static int margin_int;
static int margin_cpucl0;
static int margin_cpucl1;
static int margin_cpucl2;
static int margin_npu;
static int margin_dsu;
static int margin_disp;
static int margin_aud;
static int margin_cp;
static int margin_modem;
static int margin_g3d;
static int margin_intcam;
static int margin_cam;
static int margin_csis;
static int margin_isp;
static int margin_vpc;
static int margin_mfc;
static int margin_mfc1;
static int margin_intsci;
static int volt_offset_percent;
module_param(margin_mif, int, 0);
module_param(margin_int, int, 0);
module_param(margin_cpucl0, int, 0);
module_param(margin_cpucl1, int, 0);
module_param(margin_cpucl2, int, 0);
module_param(margin_npu, int, 0);
module_param(margin_dsu, int, 0);
module_param(margin_disp, int, 0);
module_param(margin_aud, int, 0);
module_param(margin_cp, int, 0);
module_param(margin_modem, int, 0);
module_param(margin_g3d, int, 0);
module_param(margin_intcam, int, 0);
module_param(margin_cam, int, 0);
module_param(margin_csis, int, 0);
module_param(margin_isp, int, 0);
module_param(margin_vpc, int, 0);
module_param(margin_mfc, int, 0);
module_param(margin_mfc1, int, 0);
module_param(margin_intsci, int, 0);
module_param(volt_offset_percent, int, 0);

void margin_table_init(void)
{
	init_margin_table[MARGIN_MIF] = margin_mif;
	init_margin_table[MARGIN_INT] = margin_int;
	init_margin_table[MARGIN_CPUCL0] = margin_cpucl0;
	init_margin_table[MARGIN_CPUCL1] = margin_cpucl1;
	init_margin_table[MARGIN_CPUCL2] = margin_cpucl2;
	init_margin_table[MARGIN_NPU] = margin_npu;
	init_margin_table[MARGIN_DSU] = margin_dsu;
	init_margin_table[MARGIN_DISP] = margin_disp;
	init_margin_table[MARGIN_AUD] = margin_aud;
	init_margin_table[MARGIN_CP] = margin_cp;
	init_margin_table[MARGIN_MODEM] = margin_modem;
	init_margin_table[MARGIN_G3D] = margin_g3d;
	init_margin_table[MARGIN_INTCAM] = margin_intcam;
	init_margin_table[MARGIN_CAM] = margin_cam;
	init_margin_table[MARGIN_CSIS] = margin_csis;
	init_margin_table[MARGIN_ISP] = margin_isp;
	init_margin_table[MARGIN_VPC] = margin_vpc;
	init_margin_table[MARGIN_MFC] = margin_mfc;
	init_margin_table[MARGIN_MFC1] = margin_mfc1;
	init_margin_table[MARGIN_INTSCI] = margin_intsci;
}

int fvmap_set_raw_voltage_table(unsigned int id, int uV)
{
	struct fvmap_header *fvmap_header;
	struct rate_volt_header *fv_table;
	int num_of_lv;
	int idx, i;

	idx = GET_IDX(id);

	fvmap_header = sram_fvmap_base;
	fv_table = sram_fvmap_base + fvmap_header[idx].o_ratevolt;
	num_of_lv = fvmap_header[idx].num_of_lv;

	for (i = 0; i < num_of_lv; i++)
		fv_table->table[i].volt += uV / STEP_UV;

	return 0;
}

static int get_vclk_id_from_margin_id(int margin_id)
{
	int size = cmucal_get_list_size(ACPM_VCLK_TYPE);
	int i;
	struct vclk *vclk;

	for (i = 0; i < size; i++) {
		vclk = cmucal_get_node(ACPM_VCLK_TYPE | i);

		if (vclk && vclk->margin_id == margin_id)
			return i;
	}

	return -EINVAL;
}

struct fvmap_attribute {
	struct kobj_attribute kattr;
	int margin_id;
};

#define FVMAP_ATTR(_name, _mode, _show, _store, _domain)	\
	static struct fvmap_attribute _name = {			\
		.kattr = __ATTR(_name, _mode, _show, _store),	\
		.margin_id = MARGIN_##_domain,			\
	}

static int fvmap_set_percent_margin(unsigned int id, int margin_id, int percent)
{
	int ret;

	mutex_lock(&percent_margin_lock);
	ret = exynos_acpm_set_volt_margin(id, percent);
	if (!ret)
		WRITE_ONCE(percent_margin_table[margin_id], percent);
	mutex_unlock(&percent_margin_lock);

	return ret;
}

static ssize_t fvmap_store_percent_margin(int margin_id, int percent,
					 size_t count)
{
	int idx, ret;

	idx = get_vclk_id_from_margin_id(margin_id);
	if (idx < 0)
		return idx;

	ret = fvmap_set_percent_margin(ACPM_VCLK_TYPE | idx, margin_id, percent);
	if (ret)
		return ret;

	return count;
}

static ssize_t show_margin_percent(struct kobject *kobj,
				   struct kobj_attribute *attr, char *buf)
{
	int margin_id = container_of(attr, struct fvmap_attribute, kattr)->margin_id;

	return sysfs_emit(buf, "%d\n", READ_ONCE(percent_margin_table[margin_id]));
}

static ssize_t store_margin_percent(struct kobject *kobj,
				    struct kobj_attribute *attr,
				    const char *buf, size_t count)
{
	int margin_id = container_of(attr, struct fvmap_attribute, kattr)->margin_id;
	int percent, ret;

	ret = kstrtoint(buf, 10, &percent);
	if (ret)
		return ret;

	if (percent < -100 || percent > 100)
		return -EINVAL;

	return fvmap_store_percent_margin(margin_id, percent, count);
}

#define attr_percent(_domain, _name)					\
	FVMAP_ATTR(_name##_margin_percent, 0600, show_margin_percent,	\
		   store_margin_percent, _domain)

attr_percent(MIF, mif);
attr_percent(INT, int);
attr_percent(CPUCL0, cpucl0);
attr_percent(CPUCL1, cpucl1);
attr_percent(CPUCL2, cpucl2);
attr_percent(NPU, npu);
attr_percent(DSU, dsu);
attr_percent(DISP, disp);
attr_percent(AUD, aud);
attr_percent(CP, cp);
attr_percent(MODEM, modem);
attr_percent(G3D, g3d);
attr_percent(INTCAM, intcam);
attr_percent(CAM, cam);
attr_percent(CSIS, csis);
attr_percent(ISP, isp);
attr_percent(VPC, vpc);
attr_percent(MFC, mfc);
attr_percent(MFC1, mfc1);
attr_percent(INTSCI, intsci);

static struct attribute *percent_margin_attrs[] = {
	&mif_margin_percent.kattr.attr,
	&int_margin_percent.kattr.attr,
	&cpucl0_margin_percent.kattr.attr,
	&cpucl1_margin_percent.kattr.attr,
	&cpucl2_margin_percent.kattr.attr,
	&npu_margin_percent.kattr.attr,
	&dsu_margin_percent.kattr.attr,
	&disp_margin_percent.kattr.attr,
	&aud_margin_percent.kattr.attr,
	&cp_margin_percent.kattr.attr,
	&modem_margin_percent.kattr.attr,
	&g3d_margin_percent.kattr.attr,
	&intcam_margin_percent.kattr.attr,
	&cam_margin_percent.kattr.attr,
	&csis_margin_percent.kattr.attr,
	&isp_margin_percent.kattr.attr,
	&vpc_margin_percent.kattr.attr,
	&mfc_margin_percent.kattr.attr,
	&mfc1_margin_percent.kattr.attr,
	&intsci_margin_percent.kattr.attr,
	NULL,
};

static const struct attribute_group percent_margin_group = {
	.attrs = percent_margin_attrs,
};

static int fvmap_get_uv_percent(int margin_id)
{
	return max(0, -READ_ONCE(percent_margin_table[margin_id]));
}

#ifdef CONFIG_SOC_EXYNOS2100_UNDERVOLT
static const int default_uv_percent[MAX_MARGIN_ID] = {
	[MARGIN_CPUCL0] = CONFIG_SOC_EXYNOS2100_CL0_UV,
	[MARGIN_CPUCL1] = CONFIG_SOC_EXYNOS2100_CL1_UV,
	[MARGIN_CPUCL2] = CONFIG_SOC_EXYNOS2100_CL2_UV,
	[MARGIN_G3D] = CONFIG_SOC_EXYNOS2100_GPU_UV,
};

static ssize_t show_uv_percent(struct kobject *kobj,
			       struct kobj_attribute *attr, char *buf)
{
	int margin_id = container_of(attr, struct fvmap_attribute, kattr)->margin_id;

	return sysfs_emit(buf, "%d\n", fvmap_get_uv_percent(margin_id));
}

static ssize_t store_uv_percent(struct kobject *kobj,
				struct kobj_attribute *attr,
				const char *buf, size_t count)
{
	int margin_id = container_of(attr, struct fvmap_attribute, kattr)->margin_id;
	unsigned int percent;
	int ret;

	ret = kstrtouint(buf, 10, &percent);
	if (ret)
		return ret;

	if (percent > 100)
		return -EINVAL;

	return fvmap_store_percent_margin(margin_id, -(int)percent, count);
}

FVMAP_ATTR(cpucl0_uv_percent, 0600, show_uv_percent, store_uv_percent, CPUCL0);
FVMAP_ATTR(cpucl1_uv_percent, 0600, show_uv_percent, store_uv_percent, CPUCL1);
FVMAP_ATTR(cpucl2_uv_percent, 0600, show_uv_percent, store_uv_percent, CPUCL2);
FVMAP_ATTR(gpu_uv_percent, 0600, show_uv_percent, store_uv_percent, G3D);

static struct attribute *uv_percent_attrs[] = {
	&cpucl0_uv_percent.kattr.attr,
	&cpucl1_uv_percent.kattr.attr,
	&cpucl2_uv_percent.kattr.attr,
	&gpu_uv_percent.kattr.attr,
	NULL,
};

static const struct attribute_group uv_percent_group = {
	.attrs = uv_percent_attrs,
};
#endif

static ssize_t show_fv_table(struct kobject *kobj, struct kobj_attribute *attr,
			     char *buf)
{
	int margin_id = container_of(attr, struct fvmap_attribute, kattr)->margin_id;
	const struct fvmap_header *header = fvmap_base;
	const struct rate_volt_header *table;
	int idx, uv_percent, i;
	ssize_t len;

	idx = get_vclk_id_from_margin_id(margin_id);
	if (idx < 0)
		return idx;

	if (!header[idx].num_of_lv)
		return -ENODATA;

	table = fvmap_base + header[idx].o_ratevolt;
	uv_percent = fvmap_get_uv_percent(margin_id);
	len = sysfs_emit(buf, "Freq(kHz)\tVolt(uV)");
	if (uv_percent)
		len += sysfs_emit_at(buf, len, "\t[UV: %d%%]", uv_percent);
	len += sysfs_emit_at(buf, len, "\n");

	for (i = 0; i < header[idx].num_of_lv && len < PAGE_SIZE - 50; i++) {
		unsigned int base_volt = table->table[i].volt * STEP_UV;
		unsigned int volt = base_volt * (100 - uv_percent) / 100;

		len += sysfs_emit_at(buf, len, "%-10u\t%-10u",
				     table->table[i].rate, volt);
		if (uv_percent)
			len += sysfs_emit_at(buf, len, "\t(base: %u)", base_volt);
		len += sysfs_emit_at(buf, len, "\n");
	}

	return len;
}

FVMAP_ATTR(cpucl0_fv_table, 0444, show_fv_table, NULL, CPUCL0);
FVMAP_ATTR(cpucl1_fv_table, 0444, show_fv_table, NULL, CPUCL1);
FVMAP_ATTR(cpucl2_fv_table, 0444, show_fv_table, NULL, CPUCL2);
FVMAP_ATTR(g3d_fv_table, 0444, show_fv_table, NULL, G3D);

static struct attribute *fvmap_attrs[] = {
	&cpucl0_fv_table.kattr.attr,
	&cpucl1_fv_table.kattr.attr,
	&cpucl2_fv_table.kattr.attr,
	&g3d_fv_table.kattr.attr,
	NULL,
};

static const struct attribute_group fvmap_group = {
	.name = "fv_tables",
	.attrs = fvmap_attrs,
};

#ifdef CONFIG_SEC_FACTORY
#include <soc/samsung/ect_parser.h>
#include <soc/samsung/cal-if.h>
#include "asv.h"

enum spec_volt_type {
	ASV_G_FUSED = 0,
	ASV_G_GRP
};

extern struct vclk acpm_vclk_list[];
extern unsigned int acpm_vclk_size;
#define get_domain_name(type)	(acpm_vclk_list[type].name)
#define SPEC_STR_SIZE		(30)

static ssize_t show_asv_g_spec(int id, enum spec_volt_type type,
		char *buf, unsigned int fused_addr, unsigned int bit_num)
{
	void *gen_block;
	struct ect_gen_param_table *spec;
	int asv_tbl_ver, asv_grp, tbl_size, j, vtyp_freq, num_lv;
	unsigned int fused_volt, grp_volt = 0, volt;
	struct dvfs_rate_volt rate_volt[48];
	unsigned int *spec_table = NULL;
	ssize_t size = 0, len = 0;
	char spec_str[SPEC_STR_SIZE] = {0, };
	unsigned long fused_val;
	void __iomem *fused_addr_va;

	if (id >= acpm_vclk_size) {
		pr_err("%s: cannot found dvfs domain: %d\n", __func__, id);
		goto out;
	}

	gen_block = ect_get_block("GEN");
	if (gen_block == NULL) {
		pr_err("%s: Failed to get gen block from ECT\n", __func__);
		goto out;
	}

	asv_grp = asv_get_grp(id | ACPM_VCLK_TYPE);
	if (!asv_grp) {
		pr_err("%s: There has no ASV-G information for %s group 0\n",
				__func__, get_domain_name(id));
		goto out;
	}

	len = snprintf(spec_str, SPEC_STR_SIZE, "SPEC_%s", get_domain_name(id));
	if (len < 0)
		goto out;

	spec = ect_gen_param_get_table(gen_block, spec_str);
	if (spec == NULL) {
		pr_err("%s: Failed to get spec table from ECT\n", __func__);
		goto out;
	}

	asv_tbl_ver = asv_get_table_ver();
	for (j = 0; j < spec->num_of_row; j++) {
		spec_table = &spec->parameter[spec->num_of_col * j];
		if (spec_table[0] == asv_tbl_ver) {
			grp_volt = spec_table[asv_grp + 2];
			vtyp_freq = spec_table[1];
			break;
		}
	}
	if (j == spec->num_of_row) {
		pr_err("%s: Do not support ASV-G, asv table version:%d\n", __func__, asv_tbl_ver);
		goto out;
	}

	if (!grp_volt) {
		pr_err("%s: Failed to get grp volt\n", __func__);
		goto out;
	}

	num_lv = cal_dfs_get_lv_num(id | ACPM_VCLK_TYPE);
	tbl_size = cal_dfs_get_rate_asv_table(id | ACPM_VCLK_TYPE, rate_volt);
	if (!tbl_size) {
		pr_err("%s: Failed to get asv table\n", __func__);
		goto out;
	}

	if (fused_addr) {
		if ((fused_addr & 0x9000) == 0x9000) {
			exynos_smc_readsfr((unsigned long)fused_addr, &fused_val);
		} else {
			fused_addr_va = ioremap(fused_addr, 4);
			fused_val = __raw_readl(fused_addr_va);
			iounmap(fused_addr_va);
		}

		fused_volt = (((unsigned int)fused_val & (0xff << bit_num)) >> bit_num) * 6250;
	} else {
		for (j = 0; j < num_lv; j++){
			if (rate_volt[j].rate == vtyp_freq) {
				fused_volt = rate_volt[j].volt;
				break;
			}
		}
		if (j == num_lv) {
			pr_err("%s: There has no frequency %d on %d domain\n", __func__,
					vtyp_freq, get_domain_name(id));
			goto out;
		}
	}

	volt = (type == ASV_G_FUSED) ? fused_volt : grp_volt;

	size += snprintf(buf + size, PAGE_SIZE, "%d\n", volt);
out:

	return size;
}

#define asv_g_spec(domain, id, fused_addr, bit_num)						\
static ssize_t show_asv_g_spec_##domain##_fused_volt						\
(struct kobject *kobj, struct kobj_attribute *attr, char *buf)					\
{												\
	return show_asv_g_spec(id, ASV_G_FUSED, buf, fused_addr, bit_num);			\
}												\
static struct kobj_attribute asv_g_spec_##domain##_fused_volt =					\
__ATTR(domain##_fused_volt, 0400, show_asv_g_spec_##domain##_fused_volt, NULL);			\
static ssize_t show_asv_g_spec_##domain##_grp_volt						\
(struct kobject *kobj, struct kobj_attribute *attr, char *buf)					\
{												\
	return show_asv_g_spec(id, ASV_G_GRP, buf, fused_addr, bit_num);			\
}												\
static struct kobj_attribute asv_g_spec_##domain##_grp_volt =					\
__ATTR(domain##_grp_volt, 0400, show_asv_g_spec_##domain##_grp_volt, NULL)

#define asv_g_spec_attr(domain)									\
	&asv_g_spec_##domain##_fused_volt.attr,							\
	&asv_g_spec_##domain##_grp_volt.attr

asv_g_spec(cpucl2, 4, 0x10009010, 8);
asv_g_spec(cpucl1, 3, 0x10009014, 8);
asv_g_spec(cpucl0, 2, 0x10009018, 8);
asv_g_spec(g3d, 11, 0x1000901C, 16);
asv_g_spec(mif, 0, 0x10000018, 8);
asv_g_spec(dsu, 6, 0x1000001C, 8);
asv_g_spec(intsci, 19, 0x10000020, 8);
asv_g_spec(modem, 10, 0, 24);

static struct attribute *asv_g_spec_attrs[] = {
	asv_g_spec_attr(cpucl2),
	asv_g_spec_attr(cpucl1),
	asv_g_spec_attr(cpucl0),
	asv_g_spec_attr(g3d),
	asv_g_spec_attr(mif),
	asv_g_spec_attr(dsu),
	asv_g_spec_attr(intsci),
	asv_g_spec_attr(modem),
	NULL,
};

static const struct attribute_group asv_g_spec_grp = {
	.attrs = asv_g_spec_attrs,
};
#endif	/* CONFIG_SEC_FACTORY */

unsigned int dvfs_calibrate_voltage(unsigned int rate_target, unsigned int rate_up,
		unsigned int rate_down, unsigned int volt_up, unsigned int volt_down)
{
	unsigned int volt_diff_step;
	unsigned int rate_diff;
	unsigned int rate_per_step;
	unsigned int ret;

	if (rate_up < 0x100)
		return volt_down * STEP_UV;

	if (rate_down == 0)
		return volt_up * STEP_UV;

	if ((rate_up == rate_down) || (volt_up == volt_down))
		return volt_up * STEP_UV;

	volt_diff_step = (volt_up - volt_down);
	rate_diff = rate_up - rate_down;
	rate_per_step = rate_diff / volt_diff_step;
	ret = (unsigned int)((volt_up - ((rate_up - rate_target) / rate_per_step)) + 0) * STEP_UV;

	return ret;
}

int fvmap_get_freq_volt_table(unsigned int id, void *freq_volt_table, unsigned int table_size)
{
	struct fvmap_header *fvmap_header = fvmap_base;
	struct rate_volt_header *fv_table;
	int idx, i, j;
	int num_of_lv;
	unsigned int target, rate_up, rate_down, volt_up, volt_down;
	struct freq_volt *table = (struct freq_volt *)freq_volt_table;

	if (!IS_ACPM_VCLK(id) || !fvmap_base)
		return -EINVAL;

	if (!table)
		return -ENOMEM;

	idx = GET_IDX(id);
	if (idx >= cmucal_get_list_size(ACPM_VCLK_TYPE))
		return -EINVAL;

	fvmap_header = fvmap_base;
	fv_table = fvmap_base + fvmap_header[idx].o_ratevolt;
	num_of_lv = fvmap_header[idx].num_of_lv;
	if (!num_of_lv)
		return -ENODATA;

	for (i = 0; i < table_size; i++) {
		for (j = 1; j < num_of_lv; j++) {
			rate_up = fv_table->table[j - 1].rate;
			rate_down = fv_table->table[j].rate;
			if ((table[i].rate <= rate_up) && (table[i].rate >= rate_down)) {
				volt_up = fv_table->table[j - 1].volt;
				volt_down = fv_table->table[j].volt;
				target = table[i].rate;
				table[i].volt = dvfs_calibrate_voltage(target,
						rate_up, rate_down, volt_up, volt_down);
				break;
			}
		}

		if (table[i].volt == 0) {
			if (table[i].rate > fv_table->table[0].rate)
				table[i].volt = fv_table->table[0].volt * STEP_UV;
			else if (table[i].rate < fv_table->table[num_of_lv - 1].rate)
				table[i].volt = fv_table->table[num_of_lv - 1].volt * STEP_UV;
		}
	}

	return 0;
}
EXPORT_SYMBOL_GPL(fvmap_get_freq_volt_table);

int fvmap_get_voltage_table(unsigned int id, unsigned int *table)
{
	struct fvmap_header *fvmap_header = fvmap_base;
	struct rate_volt_header *fv_table;
	int idx, i;
	int num_of_lv;

	if (!IS_ACPM_VCLK(id) || !fvmap_base)
		return 0;

	idx = GET_IDX(id);
	if (idx >= cmucal_get_list_size(ACPM_VCLK_TYPE))
		return 0;

	fvmap_header = fvmap_base;
	fv_table = fvmap_base + fvmap_header[idx].o_ratevolt;
	num_of_lv = fvmap_header[idx].num_of_lv;

	for (i = 0; i < num_of_lv; i++)
		table[i] = fv_table->table[i].volt * STEP_UV;

	return num_of_lv;

}
EXPORT_SYMBOL_GPL(fvmap_get_voltage_table);

int fvmap_get_raw_voltage_table(unsigned int id)
{
	struct fvmap_header *fvmap_header;
	struct rate_volt_header *fv_table;
	int idx, i;
	int num_of_lv;
	unsigned int table[20];

	idx = GET_IDX(id);

	fvmap_header = sram_fvmap_base;
	fv_table = sram_fvmap_base + fvmap_header[idx].o_ratevolt;
	num_of_lv = fvmap_header[idx].num_of_lv;

	for (i = 0; i < num_of_lv; i++)
		table[i] = fv_table->table[i].volt * STEP_UV;

	for (i = 0; i < num_of_lv; i++)
		printk("dvfs id : %d  %d Khz : %d uv\n", ACPM_VCLK_TYPE | id, fv_table->table[i].rate, table[i]);

	return 0;
}

static int fvmap_copy_from_sram(void *map_base, void __iomem *sram_base)
{
	struct fvmap_header *fvmap_header = map_base;
	struct clocks __iomem *clks;
	struct pll_header __iomem *plls;
	struct vclk *vclk;
	unsigned int member_addr;
	unsigned int blk_idx;
	size_t header_bytes;
	int size, margin_id, percent, ret;
	int i, j;

	size = cmucal_get_list_size(ACPM_VCLK_TYPE);
	if (size <= 0 || size > FVMAP_SIZE / sizeof(*fvmap_header))
		return -EINVAL;

	header_bytes = sizeof(*fvmap_header) * size;
	memcpy_fromio(fvmap_header, sram_base, header_bytes);

	for (i = 0; i < size; i++) {
		unsigned int offset = fvmap_header[i].o_ratevolt;
		size_t bytes = fvmap_header[i].num_of_lv * sizeof(struct rate_volt);

		if (!bytes)
			continue;
		if (offset < header_bytes || offset > FVMAP_SIZE ||
		    bytes > FVMAP_SIZE - offset)
			return -EINVAL;

		memcpy_fromio(map_base + offset, sram_base + offset, bytes);
	}

	for (i = 0; i < size; i++) {
		vclk = cmucal_get_node(ACPM_VCLK_TYPE | i);
		if (vclk == NULL)
			continue;
#ifdef CONFIG_EXYNOS_DEBUG_INFO
		pr_info("domain_id : %s - id : %x\n",
			vclk->name, fvmap_header[i].domain_id);
		pr_info("  num_of_lv      : %u\n", fvmap_header[i].num_of_lv);
		pr_info("  num_of_members : %u\n", fvmap_header[i].num_of_members);
#endif
		margin_id = vclk->margin_id;
		if (init_margin_table[margin_id])
			cal_dfs_set_volt_margin(vclk->id, init_margin_table[margin_id]);

		percent = 0;
		if (volt_offset_percent > -100 && volt_offset_percent < 100)
			percent = volt_offset_percent;
#ifdef CONFIG_SOC_EXYNOS2100_UNDERVOLT
		/* Overclock modes run without undervolting to preserve safety margin. */
		if (default_uv_percent[margin_id] && get_superfloppy_mode() < 1)
			percent = -default_uv_percent[margin_id];
#endif
		if (percent) {
			ret = fvmap_set_percent_margin(vclk->id, margin_id, percent);
			if (ret)
				pr_warn("fvmap: failed to set %s margin: %d\n", vclk->name, ret);
		}

		for (j = 0; j < fvmap_header[i].num_of_members; j++) {
			clks = sram_base + fvmap_header[i].o_members;

			if (j < fvmap_header[i].num_of_pll) {
				plls = sram_base + readw_relaxed(&clks->addr[j]);
				member_addr = readl_relaxed(&plls->addr) - 0x90000000;
			} else {
				u16 clks_addr = readw_relaxed(&clks->addr[j]);
				member_addr = (clks_addr & ~0x3) & 0xffff;
				blk_idx = clks_addr & 0x3;
				member_addr |= ((fvmap_header[i].block_addr[blk_idx]) << 16) - 0x90000000;
			}

			vclk->list[j] = cmucal_get_id_by_addr(member_addr);
#ifdef CONFIG_EXYNOS_DEBUG_INFO
			if (vclk->list[j] == INVALID_CLK_ID)
				pr_info("  Invalid addr :0x%x\n", member_addr);
			else
				pr_info("  DVFS CMU addr:0x%x\n", member_addr);
#endif
		}
#ifdef CONFIG_EXYNOS_DEBUG_INFO
		for (j = 0; j < fvmap_header[i].num_of_lv; j++) {
			const struct rate_volt_header *table;

			table = map_base + fvmap_header[i].o_ratevolt;
			pr_info("  lv : [%7d], volt = %d uV (%d %%) \n",
				table->table[j].rate, table->table[j].volt * STEP_UV,
				percent_margin_table[margin_id]);
		}
#endif
	}

	return 0;
}

static void fvmap_create_group(const char *name, const struct attribute_group *group)
{
	struct kobject *kobj;
	int ret;

	kobj = kobject_create_and_add(name, kernel_kobj);
	if (!kobj) {
		pr_err("fvmap: failed to create %s kobject\n", name);
		return;
	}

	ret = sysfs_create_group(kobj, group);
	if (ret) {
		pr_err("fvmap: failed to create %s sysfs group: %d\n", name, ret);
		kobject_put(kobj);
	}
}

int fvmap_init(void __iomem *sram_base)
{
	void *map_base;
	int ret;

	if (fvmap_base)
		return 0;

	if (!sram_base)
		return -EPROBE_DEFER;

	ret = exynos_acpm_dvfs_request_channel();
	if (ret)
		return ret;

	map_base = kzalloc(FVMAP_SIZE, GFP_KERNEL);
	if (!map_base)
		return -ENOMEM;

	pr_info("%s:fvmap initialize %p\n", __func__, sram_base);
	margin_table_init();
	ret = fvmap_copy_from_sram(map_base, sram_base);
	if (ret) {
		kfree(map_base);
		return ret;
	}

	fvmap_base = map_base;
	sram_fvmap_base = sram_base;
	fvmap_create_group("percent_margin", &percent_margin_group);
#ifdef CONFIG_SEC_FACTORY
	fvmap_create_group("asv-g", &asv_g_spec_grp);
#endif
#ifdef CONFIG_SOC_EXYNOS2100_UNDERVOLT
	fvmap_create_group("exynos_uv", &uv_percent_group);
#endif
	fvmap_create_group("fvmap", &fvmap_group);

	return 0;
}
EXPORT_SYMBOL_GPL(fvmap_init);

MODULE_LICENSE("GPL");
