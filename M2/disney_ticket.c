/*
 * ============================================================================
 *  上海迪士尼乐园票务计算系统 —— M2 基础实现阶段
 * ----------------------------------------------------------------------------
 *  本阶段范围（对应课程要求）：
 *    1. 结构体定义：Date / DateRange / PriceTable
 *    2. 单链表：DateNode / PriceNode，push / at / removeAt / clear
 *    3. 文件加载与保存：loadData / loadPrices / saveData
 *    4. 基础查询和增删改：按名称/类型/编号查询、增加、删除、修改
 *    5. 输入容错：fgets 整行读取 + 手写解析，杜绝 scanf 死循环
 *
 *  尚未实现（留到 M3）：购票计算、票价日历、最优日推荐、排序统计、
 *                      文件管理页、32 项自检、UTF-8 表格对齐、设计报告。
 * ============================================================================
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define MAX_RECORDS 500
#define DATA_FILE   "tickets.csv"
#define PRICE_FILE  "prices.csv"

/* ============================ 数据结构 ============================ */
typedef struct { int year, month, day; } Date;

typedef struct {
    Date start, end;
    int  tier;
    char type[16];
    char name[64];
} DateRange;

typedef struct {
    Date  start, end;
    int   price[4];
    int   child[4];
    int   discount;
    char  note[64];
} PriceTable;

/* ---- 单链表结点：核心数据全部用链表，不用数组 ---- */
typedef struct DateNode {
    DateRange data;
    struct DateNode *next;
} DateNode;

typedef struct PriceNode {
    PriceTable data;
    struct PriceNode *next;
} PriceNode;

DateNode  *dateHead  = NULL;   int dbCount = 0;
PriceNode *priceHead = NULL;   int ptCount = 0;

const char *TIER_NAME[] = {"常规日", "特别常规日", "高峰日", "特别高峰日"};

/* ============================ 通用工具 ============================ */
void trim(char *s) {
    int n = (int)strlen(s);
    while (n > 0 && (s[n-1] == '\n' || s[n-1] == '\r' || s[n-1] == ' ' || s[n-1] == '\t'))
        s[--n] = '\0';
}

void stripBom(char *s) {
    if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF)
        memmove(s, s + 3, strlen(s + 3) + 1);
}

int splitCsv(char *line, char *fields[], int maxFields) {
    int n = 0, i;
    char *p = line;
    fields[n++] = p;
    while (*p != '\0' && n < maxFields) {
        if (*p == ',') { *p = '\0'; fields[n++] = p + 1; }
        p++;
    }
    for (i = 0; i < n; i++) trim(fields[i]);
    return n;
}

int isLeap(int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); }

int daysInMonth(int y, int m) {
    int d[] = {0,31,28,31,30,31,30,31,31,30,31,30,31};
    if (m == 2 && isLeap(y)) return 29;
    return d[m];
}

long dateKey(Date d) { return (long)d.year * 10000 + d.month * 100 + d.day; }

int dateCmp(Date a, Date b) {
    long x = dateKey(a), y = dateKey(b);
    return (x < y) ? -1 : ((x > y) ? 1 : 0);
}

int validDate(Date d) {
    if (d.year < 1900 || d.year > 2100) return 0;
    if (d.month < 1 || d.month > 12)   return 0;
    if (d.day < 1 || d.day > daysInMonth(d.year, d.month)) return 0;
    return 1;
}

Date getToday(void) {
    Date t;
    time_t now = time(NULL);
    struct tm *p = localtime(&now);
    t.year = p->tm_year + 1900; t.month = p->tm_mon + 1; t.day = p->tm_mday;
    return t;
}

/* ============================ 单链表基础操作 ============================ */
void dateListPush(DateRange r) {
    DateNode *p = (DateNode *)malloc(sizeof(DateNode));
    if (p == NULL) return;
    p->data = r; p->next = dateHead; dateHead = p; dbCount++;
}

void priceListPush(PriceTable t) {
    PriceNode *p = (PriceNode *)malloc(sizeof(PriceNode));
    if (p == NULL) return;
    p->data = t; p->next = priceHead; priceHead = p; ptCount++;
}

/* 按编号查找（编号从 1 开始） */
DateNode *dateListAt(int index) {
    DateNode *p = dateHead;
    int i;
    for (i = 1; p != NULL && i < index; i++) p = p->next;
    return p;
}

/* 删除指定编号结点：必须保留前驱指针，否则会断链 */
int dateListRemoveAt(int index) {
    DateNode *p = dateHead, *prev = NULL;
    int i;
    for (i = 1; p != NULL && i < index; i++) { prev = p; p = p->next; }
    if (p == NULL) return 0;
    if (prev == NULL) dateHead = p->next; else prev->next = p->next;
    free(p); dbCount--; return 1;
}

void dateListClear(void) {
    DateNode *p = dateHead, *q;
    while (p) { q = p->next; free(p); p = q; }
    dateHead = NULL; dbCount = 0;
}

void priceListClear(void) {
    PriceNode *p = priceHead, *q;
    while (p) { q = p->next; free(p); p = q; }
    priceHead = NULL; ptCount = 0;
}

/* ============================ 文件加载与保存 ============================ */
int loadData(const char *path) {
    FILE *fp = fopen(path, "r");
    char line[256];
    int loaded = 0;
    if (fp == NULL) {
        printf("[失败] 未找到 %s。\n", path);
        return 0;
    }
    while (fgets(line, sizeof(line), fp) != NULL) {
        char *f[8];
        int nf, y1, m1, d1, y2, m2, d2, tier;
        DateRange r;
        stripBom(line); trim(line);
        if (line[0] == '#' || line[0] == '\0') continue;
        nf = splitCsv(line, f, 8);
        if (nf < 5 || strcmp(f[0], "type") == 0) continue;
        if (sscanf(f[1], "%d-%d-%d", &y1, &m1, &d1) != 3) continue;
        if (sscanf(f[2], "%d-%d-%d", &y2, &m2, &d2) != 3) continue;
        tier = atoi(f[3]);
        if (tier < 0 || tier > 3) tier = 0;
        memset(&r, 0, sizeof(r));
        r.start.year = y1; r.start.month = m1; r.start.day = d1;
        r.end.year = y2;   r.end.month = m2;   r.end.day = d2;
        r.tier = tier;
        strncpy(r.type, f[0], sizeof(r.type) - 1);
        strncpy(r.name, f[4], sizeof(r.name) - 1);
        dateListPush(r); loaded++;
    }
    fclose(fp);
    printf("[成功] 从 %s 加载 %d 条日期规则。\n", path, loaded);
    return loaded;
}

int loadPrices(const char *path) {
    FILE *fp = fopen(path, "r");
    char line[256];
    int loaded = 0;
    if (fp == NULL) {
        printf("[失败] 未找到 %s。\n", path);
        return 0;
    }
    while (fgets(line, sizeof(line), fp) != NULL) {
        char *f[16];
        int nf, i, y1, m1, d1, y2, m2, d2;
        PriceTable t;
        stripBom(line); trim(line);
        if (line[0] == '#' || line[0] == '\0') continue;
        nf = splitCsv(line, f, 16);
        if (nf < 10) continue;
        if (sscanf(f[0], "%d-%d-%d", &y1, &m1, &d1) != 3) continue;
        if (sscanf(f[1], "%d-%d-%d", &y2, &m2, &d2) != 3) continue;
        memset(&t, 0, sizeof(t));
        t.start.year = y1; t.start.month = m1; t.start.day = d1;
        t.end.year = y2;   t.end.month = m2;   t.end.day = d2;
        for (i = 0; i < 4; i++) {
            t.price[i] = atoi(f[2 + i]);
            t.child[i] = atoi(f[6 + i]);
        }
        t.discount = (nf >= 12) ? atoi(f[10]) : 0;
        if (t.discount <= 0 || t.discount > 100) t.discount = 75;
        strncpy(t.note, (nf >= 12) ? f[11] : ((nf >= 11) ? f[10] : ""), sizeof(t.note) - 1);
        priceListPush(t); loaded++;
    }
    fclose(fp);
    printf("[成功] 从 %s 加载 %d 期票价表。\n", path, loaded);
    return loaded;
}

int saveData(const char *path) {
    FILE *fp = fopen(path, "w");
    DateNode *p;
    if (fp == NULL) { printf("[失败] 无法写入 %s。\n", path); return 0; }
    fprintf(fp, "type,start_date,end_date,tier,name\n");
    for (p = dateHead; p != NULL; p = p->next)
        fprintf(fp, "%s,%d-%02d-%02d,%d-%02d-%02d,%d,%s\n",
                p->data.type, p->data.start.year, p->data.start.month, p->data.start.day,
                p->data.end.year, p->data.end.month, p->data.end.day,
                p->data.tier, p->data.name);
    fclose(fp);
    printf("[成功] 已保存 %d 条日期规则到 %s。\n", dbCount, path);
    return 1;
}

/* ============================ 输入容错 ============================ */
int readLine(char *buf, int size) {
    if (fgets(buf, size, stdin) == NULL) return 0;
    trim(buf);
    return 1;
}

void clearInput(void) {
    int c;
    while ((c = getchar()) != '\n' && c != EOF) ;
}

int parseDateStr(const char *s, Date *d) {
    int y, m, dd, i, len, allDigit = 1;
    if (strcmp(s, "today") == 0 || strcmp(s, "今天") == 0) { *d = getToday(); return 1; }
    len = (int)strlen(s);
    if (len == 8) {
        for (i = 0; i < 8; i++) if (s[i] < '0' || s[i] > '9') allDigit = 0;
        if (allDigit) {
            d->year  = (s[0]-'0')*1000 + (s[1]-'0')*100 + (s[2]-'0')*10 + (s[3]-'0');
            d->month = (s[4]-'0')*10 + (s[5]-'0');
            d->day   = (s[6]-'0')*10 + (s[7]-'0');
            return validDate(*d);
        }
    }
    if (sscanf(s, "%d-%d-%d", &y, &m, &dd) == 3 ||
        sscanf(s, "%d/%d/%d", &y, &m, &dd) == 3 ||
        sscanf(s, "%d.%d.%d", &y, &m, &dd) == 3) {
        d->year = y; d->month = m; d->day = dd;
        return validDate(*d);
    }
    return 0;
}

Date inputDate(const char *prompt) {
    char buf[128];
    Date d;
    for (;;) {
        printf("%s", prompt);
        if (!readLine(buf, sizeof(buf))) { puts("(输入结束)"); exit(0); }
        if (parseDateStr(buf, &d)) return d;
        printf("    输入有误！支持 2026-10-18 / 2026/10/18 / 2026.10.18 / 20261018 / today\n");
    }
}

int inputInt(const char *prompt, int lo, int hi) {
    char buf[128];
    int v;
    for (;;) {
        printf("%s", prompt);
        if (!readLine(buf, sizeof(buf))) { puts("(输入结束)"); exit(0); }
        if (sscanf(buf, "%d", &v) == 1 && v >= lo && v <= hi) return v;
        printf("    请输入 %d~%d 之间的整数\n", lo, hi);
    }
}

int inputYesNo(const char *prompt) {
    char buf[128];
    for (;;) {
        printf("%s", prompt);
        if (!readLine(buf, sizeof(buf))) { puts("(输入结束)"); exit(0); }
        if (buf[0] == 'y' || buf[0] == 'Y' || strcmp(buf, "是") == 0) return 1;
        if (buf[0] == 'n' || buf[0] == 'N' || strcmp(buf, "否") == 0 || buf[0] == '\0') return 0;
        printf("    请输入 y 或 n\n");
    }
}

void pauseEnter(void) {
    printf("\n按回车键返回主菜单...");
    clearInput();
    printf("\n");
}

/* ============================ 基础查询与增删改 ============================ */
