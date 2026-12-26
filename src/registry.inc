/* Included by the private host copy, after the registry tree helpers. */
static int onh_set_slot(const char *key, const char *name, unsigned type,
                        const void *data, uint32_t size, void *context) {
    (void)context;
    char path[1024];
    snprintf(path, sizeof path, "%s", key);
    char *part = strchr(path, '\\');
    if (part) *part++ = 0;
    int root = root_index(path);
    if (root < 0) return 0;
    rkey_t *k = subkey(&g_roots[root], part, 1);
    if (!k) return 0;
    set_value(k, name, type, data, size);
    return 1;
}

void hle_reg_load(const char *file) {
    g_reg_file = file;
    if (!onh_load_saves(file, onh_set_slot, NULL)) {
        fprintf(stderr, "[OpenNeverhood] Could not read all of saves.ini. "
                "The file is unchanged. Back it up and check the user folder before restarting.\n");
        exit(65);
    }
}

static void save_key(FILE *, rkey_t *, const char *);
static int onh_store_slots(FILE *out, void *context) {
    (void)context;
    for (int i = 0; i < 6; ++i) save_key(out, &g_roots[i], g_root_names[i]);
    return !ferror(out);
}

static unsigned reg_save(void) {
    if (!g_reg_file) return 0;
    if (onh_replace_saves(g_reg_file, onh_store_slots, NULL)) return 0;
    fprintf(stderr, "[OpenNeverhood] Save failed. Existing file preserved.\n");
    return 29u; /* ERROR_WRITE_FAULT */
}
