#ifndef CTS_OEM_H
#define CTS_OEM_H

struct chipone_ts_data;

#ifdef CONFIG_CTS_TEST_FOR_HQ
extern int cts_oem_init(struct chipone_ts_data *cts_data);
extern int cts_oem_deinit(struct chipone_ts_data *cts_data);
#else
static inline int cts_oem_init(struct chipone_ts_data *cts_data) { return 0; }
static inline int cts_oem_deinit(struct chipone_ts_data *cts_data) { return 0; }
#endif

#endif /* CTS_VENDOR_H */

