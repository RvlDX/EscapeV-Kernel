#define FILE_MAGIC 0x7f4b5355 // ' KSU', u32
#define FILE_FORMAT_VERSION 4 // u32

#define KSU_APP_PROFILE_PRESERVE_UID 9999 // NOBODY_UID
#define KSU_DEFAULT_SELINUX_DOMAIN "u:r:" KERNEL_SU_DOMAIN ":s0"

static DEFINE_MUTEX(allowlist_mutex);

// default profiles, these may be used frequently, so we cache it
static struct root_profile default_root_profile;
static struct non_root_profile default_non_root_profile;

static void __init init_default_profiles(void)
{
    kernel_cap_t full_cap = CAP_FULL_SET;

    default_root_profile.uid = 0;
    default_root_profile.gid = 0;
    default_root_profile.groups_count = 1;
    default_root_profile.groups[0] = 0;
    memcpy(&default_root_profile.capabilities.effective, &full_cap,
           sizeof(default_root_profile.capabilities.effective));
    default_root_profile.namespaces = KSU_NS_INHERITED;
    strcpy(default_root_profile.selinux_domain, KSU_DEFAULT_SELINUX_DOMAIN);

    // This means that we will umount modules by default!
    default_non_root_profile.umount_modules = true;

    default_root_profile.flags = 0;
}

struct perm_data {
    struct hlist_node list;
    struct rcu_head rcu;
    struct kref ref;
    struct app_profile profile;
};

// protected by rcu
#define ALLOW_LIST_BITS 8
static DEFINE_HASHTABLE(allow_list, ALLOW_LIST_BITS);
static u16 allow_list_count = 0;

#define KSU_ALLOWLIST_DIR "/data/adb/ksu"
#define KSU_ALLOWLIST_NAME ".allowlist"
#define KSU_ALLOWLIST_TMP KSU_ALLOWLIST_NAME ".tmp"
#define KERNEL_SU_ALLOWLIST KSU_ALLOWLIST_DIR "/" KSU_ALLOWLIST_NAME

void ksu_persistent_allow_list(void);

struct app_profile *ksu_get_app_profile(uid_t uid)
{
    struct perm_data *p = NULL;
    bool found;

retry:
    found = false;
    hash_for_each_possible_rcu (allow_list, p, list, uid) {
        if (uid == p->profile.curr_uid) {
            // found it, override it with ours
            found = true;
            break;
        }
    }

    if (!found)
        return NULL;

    if (!kref_get_unless_zero(&p->ref)) {
        goto retry;
    }

    return &p->profile;
}

static inline bool forbid_system_uid(uid_t uid)
{
#define SHELL_UID 2000
#define SYSTEM_UID 1000
    return uid < SHELL_UID && uid != SYSTEM_UID;
}

static bool profile_valid(struct app_profile *profile)
{
    if (!profile) {
        return false;
    }

    if (strnlen(profile->key, sizeof(profile->key)) >= sizeof(profile->key)) {
        pr_err("invalid app_profile key\n");
        return false;
    }

    if (profile->version != KSU_APP_PROFILE_VER) {
        pr_info("Unsupported profile version: %d\n", profile->version);
        return false;
    }

    if (profile->allow_su) {
        if (profile->rp_config.profile.groups_count > KSU_MAX_GROUPS) {
            pr_err("invalid groups_count in app_profile: %s\n", profile->key);
            return false;
        }

        static const size_t domain_len = sizeof(profile->rp_config.profile.selinux_domain);
        size_t len = strnlen(profile->rp_config.profile.selinux_domain, domain_len);

        if (len == 0 || len >= domain_len) {
            pr_err("invalid selinux_domain in app_profile: %s\n", profile->key);
            return false;
        }
    }

    return true;
}

static void release_perm_data(struct kref *ref)
{
    struct perm_data *p = container_of(ref, struct perm_data, ref);
    kfree_rcu(p, rcu);
}

static void put_perm_data(struct perm_data *data)
{
    kref_put(&data->ref, release_perm_data);
}

static bool allowlist_profile_valid(struct app_profile *profile)
{
    return profile_valid(profile) &&
           (profile->curr_uid != KSU_APP_PROFILE_PRESERVE_UID || !strcmp(profile->key, "$"));
}

static void allowlist_profile_updated(struct app_profile *profile)
{
#ifdef CONFIG_KSU_SUSFS
    if (profile->allow_su && profile->curr_uid != KSU_APP_PROFILE_PRESERVE_UID) {
        struct task_struct *proc, *thr;

        rcu_read_lock();
        for_each_process_thread(proc, thr) {
            if (task_uid(thr).val == (uid_t)profile->curr_uid) {
                clear_tsk_thread_flag(thr, TIF_PROC_NO_SU);
                clear_tsk_thread_flag(thr, TIF_PROC_UMOUNTED);
                clear_tsk_thread_flag(thr, TIF_PROC_UMOUNTED_FOR_ZYGOTE_NEXT);
            }
        }
        rcu_read_unlock();
    }
#endif
}

// Caller holds allowlist_mutex and has reserved capacity for any new UID.
static void allowlist_install(struct perm_data *np)
{
    struct app_profile *profile = &np->profile;
    struct perm_data *p;

    kref_init(&np->ref);
    hash_for_each_possible (allow_list, p, list, profile->curr_uid) {
        if (profile->curr_uid == p->profile.curr_uid) {
            if (strcmp(profile->key, p->profile.key) != 0) {
                pr_warn("ksu_set_app_profile: key changed: uid=%d orig=%s new=%s\n", profile->curr_uid, p->profile.key,
                        profile->key);
            }
            hlist_replace_rcu(&p->list, &np->list);
            put_perm_data(p);
            goto out;
        }
    }

    if (profile->allow_su) {
        pr_info("set root profile, key: %s, uid: %d, gid: %d, context: %s\n", profile->key, profile->curr_uid,
                profile->rp_config.profile.gid, profile->rp_config.profile.selinux_domain);
    } else {
        pr_info("set app profile, key: %s, uid: %d, umount modules: %d\n", profile->key, profile->curr_uid,
                profile->nrp_config.profile.umount_modules);
    }

    hash_add_rcu(allow_list, &np->list, np->profile.curr_uid);
    ++allow_list_count;
out:
    if (unlikely(profile->curr_uid == KSU_APP_PROFILE_PRESERVE_UID)) {
        // set default non root profile
        default_non_root_profile.umount_modules = profile->nrp_config.profile.umount_modules;
    }
}

static bool allowlist_has_uid(uid_t uid)
{
    struct perm_data *p;

    hash_for_each_possible (allow_list, p, list, uid) {
        if (p->profile.curr_uid == uid)
            return true;
    }
    return false;
}

int ksu_set_app_profile(struct app_profile *profile)
{
    struct perm_data *np;

    if (!allowlist_profile_valid(profile))
        return -EINVAL;
    np = kzalloc(sizeof(*np), GFP_KERNEL);
    if (!np)
        return -ENOMEM;
    memcpy(&np->profile, profile, sizeof(*profile));

    mutex_lock(&allowlist_mutex);
    if (unlikely(allow_list_count == U16_MAX && !allowlist_has_uid(profile->curr_uid))) {
        mutex_unlock(&allowlist_mutex);
        kfree(np);
        return -E2BIG;
    }
    allowlist_install(np);
    mutex_unlock(&allowlist_mutex);
    allowlist_profile_updated(profile);
    return 0;
}

bool __ksu_is_allow_uid(uid_t uid)
{
    struct perm_data *p;

    if (forbid_system_uid(uid)) {
        // do not bother going through the list if it's system
        return false;
    }

    if (unlikely(is_uid_manager(uid))) {
        // manager is always allowed!
        return true;
    }

    if (unlikely(allow_shell) && uid == SHELL_UID) {
        return true;
    }

    rcu_read_lock();
    hash_for_each_possible_rcu (allow_list, p, list, uid) {
        if (uid == p->profile.curr_uid && p->profile.allow_su) {
            rcu_read_unlock();
            return true;
        }
    }
    rcu_read_unlock();

    return false;
}

bool ksu_is_uid_granted_root(uid_t uid)
{
    if (unlikely(uid == 0)) {
        // already root, but only allow our domain.
        return is_ksu_domain();
    }
    return __ksu_is_allow_uid(uid);
}

bool __ksu_is_allow_uid_for_current(uid_t uid)
{
    if (unlikely(uid == SHELL_UID) && !ksu_shell_su_allowed_for_current()) {
        return false;
    }
    return ksu_is_uid_granted_root(uid);
}

bool ksu_uid_should_umount(uid_t uid)
{
    struct app_profile *profile;
    bool res;
    if (unlikely(is_uid_manager(uid))) {
        // we should not umount on manager!
        return false;
    }

    rcu_read_lock();
    profile = ksu_get_app_profile(uid);
    if (!profile) {
        // no app profile found, it must be non root app
        res = default_non_root_profile.umount_modules;
    } else if (profile->allow_su) {
        // if found and it is granted to su, we shouldn't umount for it
        res = false;
    } else {
        // found an app profile
        if (profile->nrp_config.use_default) {
            res = default_non_root_profile.umount_modules;
        } else {
            res = profile->nrp_config.profile.umount_modules;
        }
    }
    rcu_read_unlock();

    if (profile)
        ksu_put_app_profile(profile);
    return res;
}

void ksu_put_app_profile(struct app_profile *profile)
{
    struct perm_data *p = container_of(profile, struct perm_data, profile);
    put_perm_data(p);
}

struct root_profile *ksu_get_root_profile(uid_t uid)
{
    struct perm_data *p = NULL;
    struct root_profile *res;

    rcu_read_lock();
    if (is_uid_manager(uid)) {
        goto use_default;
    }

    if (unlikely(allow_shell && uid == SHELL_UID)) {
        goto use_default;
    }

retry:
    res = NULL;
    hash_for_each_possible_rcu (allow_list, p, list, uid) {
        if (uid == p->profile.curr_uid && p->profile.allow_su) {
            if (!p->profile.rp_config.use_default) {
                if (!kref_get_unless_zero(&p->ref)) {
                    goto retry;
                }
                res = &p->profile.rp_config.profile;
            }
            break;
        }
    }

    if (unlikely(!res)) {
    use_default:
        res = &default_root_profile;
    }

    rcu_read_unlock();
    return res;
}

void ksu_put_root_profile(struct root_profile *profile)
{
    if (likely(profile == &default_root_profile))
        return;
    struct perm_data *p = container_of(profile, struct perm_data, profile.rp_config.profile);
    put_perm_data(p);
}

bool ksu_get_allow_list(int *array, u16 length, u16 *out_length, u16 *out_total, bool allow)
{
    struct perm_data *p = NULL;
    u16 i = 0, j = 0;
    int iter;
    rcu_read_lock();
    hash_for_each_rcu (allow_list, iter, p, list) {
        if (p->profile.allow_su == allow && !is_uid_manager(p->profile.curr_uid)) {
            if (j < length) {
                array[j++] = p->profile.curr_uid;
            }
            ++i;
        }
    }
    rcu_read_unlock();
    if (out_length) {
        *out_length = j;
    }
    if (out_total) {
        *out_total = i;
    }

    return true;
}

static DEFINE_MUTEX(allowlist_save_mutex);

static int allowlist_write(struct file *fp, const void *data, size_t size, loff_t *off)
{
    ssize_t n = kernel_write(fp, data, size, off);

    return n < 0 ? n : (n == size ? 0 : -EIO);
}

static int allowlist_snapshot(struct file *fp)
{
    const u32 header[] = { FILE_MAGIC, FILE_FORMAT_VERSION };
    struct perm_data *p;
    loff_t off = 0;
    int i, err;

    err = allowlist_write(fp, header, sizeof(header), &off);
    if (err)
        return err;

    mutex_lock(&allowlist_mutex);
    hash_for_each (allow_list, i, p, list) {
        err = allowlist_write(fp, &p->profile, sizeof(p->profile), &off);
        if (err)
            goto unlock;
    }
unlock:
    mutex_unlock(&allowlist_mutex);
    return err;
}

// A NULL expected dentry removes a stale temp left by an interrupted save.
static int allowlist_finish_temp(const struct path *path, struct dentry *expected, bool publish)
{
    struct dentry *dir = path->dentry, *tmp, *dst;
    struct inode *inode = d_inode(dir);
    int err;

    lock_rename(dir, dir);
    tmp = lookup_one_len(KSU_ALLOWLIST_TMP, dir, sizeof(KSU_ALLOWLIST_TMP) - 1);
    if (IS_ERR(tmp)) {
        err = PTR_ERR(tmp);
        goto unlock;
    }
    if (d_is_negative(tmp)) {
        err = expected ? -ESTALE : 0;
        goto put_tmp;
    }
    if ((expected && expected != tmp) || !d_is_reg(tmp)) {
        err = -ESTALE;
        goto put_tmp;
    }
    if (!publish) {
        err = security_path_unlink(path, tmp);
        if (!err)
            err = vfs_unlink(inode, tmp, NULL);
        goto put_tmp;
    }
    dst = lookup_one_len(KSU_ALLOWLIST_NAME, dir, sizeof(KSU_ALLOWLIST_NAME) - 1);
    if (IS_ERR(dst)) {
        err = PTR_ERR(dst);
        goto put_tmp;
    }
    if (d_is_positive(dst) && !d_is_reg(dst)) {
        err = -EINVAL;
    } else {
        err = security_path_rename(path, tmp, path, dst, 0);
        if (!err)
            err = vfs_rename(inode, tmp, inode, dst, NULL, 0);
    }
    dput(dst);
put_tmp:
    dput(tmp);
unlock:
    unlock_rename(dir, dir);
    return err;
}

static int allowlist_save(struct file *dir)
{
    const struct path *path = &dir->f_path;
    struct dentry *tmp;
    struct file *fp;
    int err, ret;

    err = mnt_want_write(path->mnt);
    if (err)
        return err;
    err = allowlist_finish_temp(path, NULL, false);
    if (err)
        goto drop_write;
    fp = file_open_root(path->dentry, path->mnt, KSU_ALLOWLIST_TMP,
                        O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
    if (IS_ERR(fp)) {
        err = PTR_ERR(fp);
        goto drop_write;
    }
    tmp = dget(fp->f_path.dentry);
    err = allowlist_snapshot(fp);
    if (!err)
        err = vfs_fsync(fp, 0);
    ret = filp_close(fp, NULL);
    if (!err)
        err = ret;
    if (!err)
        err = allowlist_finish_temp(path, tmp, true);
    if (err) {
        ret = allowlist_finish_temp(path, tmp, false);
        if (ret)
            pr_err("allowlist temp cleanup failed: %d\n", ret);
    }
    dput(tmp);
drop_write:
    mnt_drop_write(path->mnt);
    return err;
}

static void do_persistent_allow_list_work(struct work_struct *work)
{
    const struct cred *saved;
    struct file *dir;
    int err;

    if (!ksu_cred) {
        pr_err("allowlist not saved: no credentials\n");
        return;
    }
    mutex_lock(&allowlist_save_mutex);
    saved = override_creds(ksu_cred);
    dir = filp_open(KSU_ALLOWLIST_DIR, O_DIRECTORY | O_RDONLY, 0);
    err = PTR_ERR_OR_ZERO(dir);
    if (!err) {
        err = allowlist_save(dir);
        if (!err) {
            int ret = vfs_fsync(dir, 0);

            if (ret)
                pr_err("allowlist replaced but directory sync failed: %d\n", ret);
        }
        filp_close(dir, NULL);
    }
    if (err)
        pr_err("allowlist not saved; previous file retained: %d\n", err);
    revert_creds(saved);
    mutex_unlock(&allowlist_save_mutex);
}

static DECLARE_WORK(persistent_allow_list_work, do_persistent_allow_list_work);

void ksu_persistent_allow_list(void)
{
    schedule_work(&persistent_allow_list_work);
}

static void migrate_profile(u32 version, struct app_profile *profile)
{
    char *domain;
    static const size_t domain_len = sizeof(profile->rp_config.profile.selinux_domain);

    switch (version) {
    case 2:
        if (profile->allow_su) {
            domain = profile->rp_config.profile.selinux_domain;
            if (strncmp(domain, "u:r:su:s0", domain_len) == 0) {
                strscpy_pad(domain, KSU_DEFAULT_SELINUX_DOMAIN, domain_len);
                pr_info("migrated domain of profile: %s\n", profile->key);
            }
        }
#if LINUX_VERSION_CODE > KERNEL_VERSION(5, 6, 0)
        fallthrough;
#else
        /* fall through */
#endif
    case 3:
        if (profile->allow_su) {
            profile->rp_config.profile.flags = FLAG_KSU_NO_NEW_PRIVS;
        }
        break;
    }

    profile->version = KSU_APP_PROFILE_VER;
}

struct allowlist_pending {
    DECLARE_HASHTABLE(entries, ALLOW_LIST_BITS);
};

static int allowlist_stage(struct allowlist_pending *pending, struct file *fp, u32 *version)
{
    const size_t legacy_size = 776;
    struct perm_data *p, *np;
    loff_t off = 0, size = i_size_read(file_inode(fp));
    u32 header[2];
    size_t len;
    ssize_t n;

    BUILD_BUG_ON(sizeof(struct app_profile) < 776);
    n = kernel_read(fp, header, sizeof(header), &off);
    if (n != sizeof(header))
        return n < 0 ? n : -EIO;
    *version = header[1];
    if (header[0] != FILE_MAGIC || *version < 2 || *version > FILE_FORMAT_VERSION)
        return -EINVAL;
    len = *version < 4 ? legacy_size : sizeof(struct app_profile);
    if (size < off || size - off > (loff_t)U16_MAX * len || (size - off) % len)
        return -EINVAL;

    while (off < size) {
        struct app_profile *profile;

        np = kzalloc(sizeof(*np), GFP_KERNEL);
        if (!np)
            return -ENOMEM;
        profile = &np->profile;
        n = kernel_read(fp, profile, len, &off);
        if (n != len) {
            kfree(np);
            return n < 0 ? n : -EIO;
        }
        // Migration logs the key before normal profile validation.
        if (!memchr(profile->key, 0, sizeof(profile->key))) {
            kfree(np);
            return -EINVAL;
        }
        migrate_profile(*version, profile);
        if (!allowlist_profile_valid(profile)) {
            kfree(np);
            return -EINVAL;
        }
        hash_for_each_possible (pending->entries, p, list, profile->curr_uid) {
            if (p->profile.curr_uid == profile->curr_uid) {
                hash_del(&p->list);
                kfree(p);
                break;
            }
        }
        hash_add(pending->entries, &np->list, profile->curr_uid);
    }
    return off == size && i_size_read(file_inode(fp)) == size ? 0 : -EIO;
}

static int allowlist_merge(struct allowlist_pending *pending)
{
    struct perm_data *p;
    struct hlist_node *tmp;
    unsigned int total;
    int i;

    mutex_lock(&allowlist_mutex);
    total = allow_list_count;
    hash_for_each (pending->entries, i, p, list) {
        if (!allowlist_has_uid(p->profile.curr_uid) && ++total > U16_MAX) {
            mutex_unlock(&allowlist_mutex);
            return -E2BIG;
        }
    }
    // All reads, checks and allocations succeeded. Installation cannot fail.
    hash_for_each_safe (pending->entries, i, tmp, p, list) {
        hash_del(&p->list);
        allowlist_install(p);
        allowlist_profile_updated(&p->profile);
    }
    mutex_unlock(&allowlist_mutex);
    return 0;
}

void ksu_load_allow_list(void)
{
    struct allowlist_pending *pending;
    struct perm_data *p;
    struct hlist_node *tmp;
    struct file *fp;
    u32 version = 0;
    int i, err, ret;

    mutex_lock(&allowlist_save_mutex);
    pending = kzalloc(sizeof(*pending), GFP_KERNEL);
    if (!pending) {
        err = -ENOMEM;
        goto out;
    }
    fp = filp_open(KERNEL_SU_ALLOWLIST, O_RDONLY, 0);
    if (IS_ERR(fp)) {
        err = PTR_ERR(fp);
        goto free_pending;
    }
    err = allowlist_stage(pending, fp, &version);
    ret = filp_close(fp, NULL);
    if (!err)
        err = ret;
    if (!err)
        err = allowlist_merge(pending);
free_pending:
    hash_for_each_safe (pending->entries, i, tmp, p, list) {
        hash_del(&p->list);
        kfree(p);
    }
    kfree(pending);
out:
    mutex_unlock(&allowlist_save_mutex);
    if (err)
        pr_err("allowlist load failed; profiles unchanged: %d\n", err);
    else if (version < FILE_FORMAT_VERSION)
        ksu_persistent_allow_list();
}

void ksu_prune_allowlist(bool (*is_uid_valid)(uid_t, char *, void *), void *data)
{
    struct perm_data *np = NULL;
    struct hlist_node *tmp;
    int i;

    if (!ksu_boot_completed) {
        pr_info("boot not completed, skip prune\n");
        return;
    }

    bool modified = false;
    mutex_lock(&allowlist_mutex);
    hash_for_each_safe (allow_list, i, tmp, np, list) {
        uid_t uid = np->profile.curr_uid;
        char *package = np->profile.key;
        // we use this uid for special cases, don't prune it!
        bool is_preserved_uid = uid == KSU_APP_PROFILE_PRESERVE_UID || uid == WEBVIEW_ZYGOTE_UID;
        if (!is_preserved_uid && !is_uid_valid(uid, package, data)) {
            modified = true;
            hlist_del_rcu(&np->list);
            put_perm_data(np);
            --allow_list_count;
        }
    }
    mutex_unlock(&allowlist_mutex);

    if (modified) {
        smp_mb();
        ksu_persistent_allow_list();
    }
}

void __init ksu_allowlist_init(void)
{
    init_default_profiles();
}

void __exit ksu_allowlist_exit(void)
{
    struct perm_data *np = NULL;
    struct hlist_node *tmp;
    int i;

    flush_work(&persistent_allow_list_work);

    // free allowlist
    mutex_lock(&allowlist_mutex);
    hash_for_each_safe (allow_list, i, tmp, np, list) {
        hlist_del(&np->list);
        put_perm_data(np);
    }
    mutex_unlock(&allowlist_mutex);
}
