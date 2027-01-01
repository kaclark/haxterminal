#define _GNU_SOURCE
#include <http.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *products[] = {"hax8", "haxterminal", "haxbrowser"};
static const char *platforms[] = {"linux", "macos"};
static const char *architectures[] = {"x86_64", "arm64"};
static const char *page;

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define STR(s) ((fio_str_info_s){.data = (char *)(s), .len = strlen(s)})
#define HEADER(h, name, value) http_set_header2(h, STR(name), STR(value))

static int valid_name(const char *name) {
    const char *allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._";
    return *name && *name != '.' && !strstr(name, "..") && !name[strspn(name, allowed)];
}

// Each pointer names a completed, versioned package. The publisher updates
// it by rename after the archive and checksum are both readable.
static int build(FILE *out, const char *product, int system, int arch) {
    char key[80], file[256], path[320];
    snprintf(key, sizeof key, "%s-%s-%s", product, platforms[system], architectures[arch]);
    snprintf(path, sizeof path, "releases/%s.current", key);
    FILE *current = fopen(path, "r");
    if (!current) return 0;
    int ok = fgets(file, sizeof file, current) != NULL;
    fclose(current);
    if (!ok) return 0;
    file[strcspn(file, "\r\n")] = 0;
    if (!valid_name(file) || strncmp(file, key, strlen(key)) || file[strlen(key)] != '-') return 0;
    struct stat st;
    snprintf(path, sizeof path, "releases/%s", file);
    if (lstat(path, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) return 0;
    snprintf(path, sizeof path, "releases/%s.sha256", file);
    if (access(path, R_OK)) return 0;
    const char *chip = system ? (arch ? "Apple silicon" : "Intel") : (arch ? "ARM64" : "x86-64");
    fprintf(out, "<div class=package><a download href=\"/downloads/%s\">%s ↓</a>"
            "<small>%s · %.2f MiB</small><a class=sum href=\"/downloads/%s.sha256\" download>SHA-256</a></div>",
            file, chip, file + strlen(key) + 1, st.st_size / 1048576., file);
    return 1;
}

static void index_page(http_s *h, int head) {
    char *html = NULL;
    size_t size = 0;
    FILE *out = open_memstream(&html, &size);
    if (!out) { http_send_error(h, 500); return; }
    const char *cursor = page;
    for (size_t i = 0; i < COUNT(products); ++i) {
        char marker[64];
        snprintf(marker, sizeof marker, "<!-- %s -->", products[i]);
        const char *pos = strstr(cursor, marker);
        if (!pos) break;
        fwrite(cursor, 1, pos - cursor, out);
        cursor = pos + strlen(marker);
        for (size_t s = 0; s < COUNT(platforms); ++s) {
            fprintf(out, "<section><h3><svg aria-hidden=true><use href=\"#%s\"/></svg>%s</h3>",
                    platforms[s], s ? "macOS" : "Linux");
            int found = 0;
            for (size_t a = 0; a < COUNT(architectures); ++a)
                found += build(out, products[i], s, a);
            if (!found) fputs("<p>No build published yet.</p>", out);
            fputs("</section>", out);
        }
    }
    fputs(cursor, out);
    fclose(out);
    HEADER(h, "content-type", "text/html; charset=utf-8");
    if (head) {
        http_set_header(h, HTTP_HEADER_CONTENT_LENGTH, fiobj_num_new(size));
        http_finish(h);
    } else http_send_body(h, html, size);
    free(html);
}

// Media players probe with bytes=0-1 and seek with open-ended ranges.
// Ignore malformed or multipart requests and serve the complete file.
static int video_range(http_s *h, size_t size, size_t *first, size_t *last) {
    FIOBJ header = fiobj_hash_get2(h->headers, fiobj_hash_string("range", 5));
    if (!header || !FIOBJ_TYPE_IS(header, FIOBJ_T_STRING)) return 0;
    fio_str_info_s range = fiobj_obj2cstr(header);
    if (range.len < 8 || strncmp(range.data, "bytes=", 6)) return 0;
    const char *start = range.data + 6;
    const char *dash = start + strspn(start, "0123456789");
    if (*dash != '-') return 0;
    const char *end = dash + 1;
    if (end + strspn(end, "0123456789") != range.data + range.len) return 0;
    if (dash == start) {
        size_t suffix = strtoull(end, NULL, 10);
        *first = suffix >= size ? 0 : size - suffix;
        *last = size - 1;
    } else {
        *first = strtoull(start, NULL, 10);
        *last = *end ? strtoull(end, NULL, 10) : size - 1;
        if (*last >= size) *last = size - 1;
    }
    return 1;
}

static void send_video(http_s *h, int fd, size_t size) {
    size_t first, last;
    if (!video_range(h, size, &first, &last)) {
        http_sendfile(h, fd, size, 0);
        return;
    }
    char value[96];
    if (first >= size || first > last) {
        snprintf(value, sizeof value, "bytes */%zu", size);
        HEADER(h, "content-range", value);
        h->status = 416;
        close(fd);
        http_finish(h);
        return;
    }
    snprintf(value, sizeof value, "bytes %zu-%zu/%zu", first, last, size);
    HEADER(h, "content-range", value);
    h->status = 206;
    http_sendfile(h, fd, last - first + 1, first);
}

static void request(http_s *h) {
    fio_str_info_s path = fiobj_obj2cstr(h->path);
    fio_str_info_s method = fiobj_obj2cstr(h->method);
    int head = !strcmp(method.data, "HEAD");
    if (!head && strcmp(method.data, "GET")) {
        HEADER(h, "allow", "GET, HEAD");
        http_send_error(h, 405);
        return;
    }
    HEADER(h, "x-content-type-options", "nosniff");
    HEADER(h, "content-security-policy", "default-src 'self'; script-src 'self' 'wasm-unsafe-eval'; object-src 'none'; base-uri 'none'; frame-ancestors 'none'");
    if (!path.len || path.data[0] != '/' || strlen(path.data) != path.len) goto missing;
    if (!strcmp(path.data, "/install.sh")) {
        HEADER(h, "cache-control", "no-cache");
        h->status = 302;
        HEADER(h, "location", "https://raw.githubusercontent.com/kaclark/haxterminal/main/install.sh");
        http_finish(h);
        return;
    }
    if (!strcmp(path.data, "/") || !strcmp(path.data, "/index.html")) {
        HEADER(h, "cache-control", "no-cache");
        index_page(h, head);
        return;
    }
    if (!strncmp(path.data, "/downloads/", 11)) {
        const char *name = path.data + 11;
        char local[320];
        struct stat st;
        if (!valid_name(name) || strlen(name) > 262) goto missing;
        const char *ext = strrchr(name, '.');
        if (!ext || (strcmp(ext, ".gz") && strcmp(ext, ".zip") && strcmp(ext, ".dmg") &&
                     strcmp(ext, ".sha256"))) goto missing;
        snprintf(local, sizeof local, "releases/%s", name);
        if (lstat(local, &st) || !S_ISREG(st.st_mode)) goto missing;
        HEADER(h, "content-disposition", "attachment");
        if (!http_sendfile2(h, "releases", 8, path.data + 10, path.len - 10)) return;
        goto missing;
    }
    const char *asset = path.data + 1;
    if (!valid_name(asset) || path.len > 100) goto missing;
    static const struct { const char *suffix, *type; } types[] = {
        {".css", "text/css"}, {".js", "text/javascript"}, {".wasm", "application/wasm"},
        {".svg", "image/svg+xml"}, {".webp", "image/webp"}, {".png", "image/png"},
        {".mp4", "video/mp4"}, {".webm", "video/webm"},
        {".webmanifest", "application/manifest+json"}, {".woff2", "font/woff2"}
    };
    const char *suffix = strrchr(asset, '.');
    for (size_t i = 0; suffix && i < COUNT(types); ++i) {
        if (strcmp(suffix, types[i].suffix)) continue;
        char local[120];
        snprintf(local, sizeof local, "public/%s", asset);
        int fd = open(local, O_RDONLY | O_NOFOLLOW);
        if (fd < 0) break;
        struct stat st;
        if (fstat(fd, &st) || !S_ISREG(st.st_mode)) { close(fd); break; }
        HEADER(h, "content-type", types[i].type);
        int video = !strncmp(types[i].type, "video/", 6);
        if (video) HEADER(h, "accept-ranges", "bytes");
        HEADER(h, "cache-control", video ? "public, max-age=3600" : "no-cache");
        if (head) {
            close(fd);
            http_set_header(h, HTTP_HEADER_CONTENT_LENGTH, fiobj_num_new(st.st_size));
            http_finish(h);
        } else if (video) send_video(h, fd, st.st_size);
        else http_sendfile(h, fd, st.st_size, 0);
        return;
    }
missing:
    http_send_error(h, 404);
}

int main(void) {
    FILE *f = fopen("public/index.html", "r");
    if (!f) { perror("index.html"); return 1; }
    char *buf = NULL;
    size_t cap = 0;
    if (getdelim(&buf, &cap, 0, f) < 1) return 1;
    fclose(f);
    page = buf;
    if (http_listen("8080", "0.0.0.0", .on_request = request, .max_body_size = 1024) == -1) return 1;
    fio_start(.threads = 2, .workers = 1);
    return 0;
}
