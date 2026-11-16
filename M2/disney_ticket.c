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

