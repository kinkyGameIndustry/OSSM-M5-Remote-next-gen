#include "update_image.h"

#include <stdio.h>
#include <string.h>

UpdateImageCheck::UpdateImageCheck(const char *marker) {
  const char *versionStart = strrchr(marker, ':');
  prefixLen = versionStart ? (size_t)(versionStart - marker) + 1 : 0;
  if (prefixLen == 0 || prefixLen >= sizeof(prefix)) {
    bad = true;
    prefixLen = 0;
    return;
  }
  memcpy(prefix, marker, prefixLen);
  // Where to go on after a mismatch, as the prefix repeats its first letters
  fallback[0] = 0;
  for (size_t i = 1, k = 0; i < prefixLen; i++) {
    while (k > 0 && prefix[i] != prefix[k]) k = fallback[k - 1];
    if (prefix[i] == prefix[k]) k++;
    fallback[i] = (uint8_t)k;
  }
}

void UpdateImageCheck::feed(const uint8_t *data, size_t len) {
  // ESP image magic at 0, app description magic (0xABCD5432) at 32. The full
  // image for USB starts with the bootloader, which has no app description.
  static const uint8_t APP_DESC[4] = {0x32, 0x54, 0xCD, 0xAB};
  for (size_t i = 0; i < len && !bad; i++, total++) {
    uint8_t c = data[i];
    if (total == 0 && c != 0xE9) bad = true;
    if (total >= 32 && total < 36 && c != APP_DESC[total - 32]) bad = true;
    if (found || bad) continue;
    if (inVersion) {
      if (c == ';' && textLen > 0) {
        text[textLen] = '\0';
        found = true;
        continue;
      }
      if (((c >= '0' && c <= '9') || c == '.') && textLen + 1 < sizeof(text)) {
        text[textLen++] = (char)c;
        continue;
      }
      inVersion = false;  // not a whole marker: go on searching from here
      matched = 0;
    }
    while (matched > 0 && (char)c != prefix[matched]) matched = fallback[matched - 1];
    if ((char)c == prefix[matched]) matched++;
    if (matched == prefixLen) {
      matched = 0;
      textLen = 0;
      inVersion = true;
    }
  }
}

bool updateParseVersion(const char *text, int out[3]) {
  if (text == nullptr) return false;
  if (*text == 'v' || *text == 'V') text++;
  char extra;
  if (sscanf(text, "%3d.%3d.%3d%c", &out[0], &out[1], &out[2], &extra) != 3) return false;
  return out[0] >= 0 && out[1] >= 0 && out[2] >= 0;
}

bool updateIsNewer(const char *candidate, const char *current) {
  int a[3], b[3];
  if (!updateParseVersion(candidate, a) || !updateParseVersion(current, b)) return false;
  for (int i = 0; i < 3; i++) {
    if (a[i] != b[i]) return a[i] > b[i];
  }
  return false;
}

bool updateTagFromLocation(const char *location, char *out, size_t size) {
  const char *tag = location ? strstr(location, "/releases/tag/") : nullptr;
  if (tag == nullptr) return false;
  tag += strlen("/releases/tag/");
  int version[3];
  if (strlen(tag) >= size || !updateParseVersion(tag, version)) return false;
  strcpy(out, tag);
  return true;
}

bool updateAssetUrl(const char *repo, const char *tag, const char *app, const char *target, int chargeMa, char *out,
                    size_t size) {
  int v[3];
  if (!updateParseVersion(tag, v)) return false;
  int len = snprintf(out, size, "https://github.com/%s/releases/download/%s/%s_%s_%d-%d-%d_charge-%dmA-ota.bin", repo,
                     tag, app, target, v[0], v[1], v[2], chargeMa);
  return len > 0 && (size_t)len < size;
}

bool updateIsNewerOssm(const char *candidate, const char *current) {
  char base[UPDATE_VERSION_SIZE];
  size_t len = strcspn(current, "-+");
  if (len >= sizeof(base)) return false;
  memcpy(base, current, len);
  base[len] = '\0';
  int a[3], b[3];
  if (!updateParseVersion(candidate, a) || !updateParseVersion(base, b)) return false;
  for (int i = 0; i < 3; i++) if (a[i] != b[i]) return a[i] > b[i];
  return current[len] == '-';
}

bool updateFindSum(const char *sums, const char *file, char out[65]) {
  size_t fileLen = strlen(file);
  for (const char *line = sums; line && *line; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : nullptr) {
    if (strspn(line, "0123456789abcdef") != 64) continue;
    const char *name = line + 64;
    name += strspn(name, " *");
    if (strncmp(name, file, fileLen) != 0 || !strchr("\r\n", name[fileLen])) continue;
    memcpy(out, line, 64);
    out[64] = '\0';
    return true;
  }
  return false;
}

bool updateIsOssmImage(const uint8_t *data, size_t size, const char *board, const char *version) {
  static const uint8_t APP[] = {0x32, 0x54, 0xCD, 0xAB};
  if (size < 112 || data[0] != 0xE9 || data[12] != 9 || data[13] != 0 || memcmp(data + 32, APP, 4) != 0) return false;
  size_t boardLen = strlen(board), versionLen = strlen(version);
  return boardLen > 0 && boardLen < 32 && versionLen > 0 && versionLen < 32 && memcmp(data + 48, version, versionLen + 1) == 0 &&
         memcmp(data + 80, board, boardLen + 1) == 0;
}
