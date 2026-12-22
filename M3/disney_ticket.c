/*
 * ============================================================================
 *  上海迪士尼乐园票务计算系统 —— 数据文件驱动版 v3
 * ----------------------------------------------------------------------------
 *  【设计思想】把"会变的东西"全部放进外部数据文件，程序只保留不变的计算逻辑：
 *    1) tickets.csv —— 特定日期（法定节假日/园区活动/预测节假日/调休补班日），
 *                      决定某一天属于哪个"票价等级"
 *    2) prices.csv  —— 历年票价表，决定"各等级多少钱"以及折扣率
 *    新增年份或活动只需往 csv 追加一行，代码不用改、不用重新编译。
 *
 *  【v4 符合 2026 版课程设计要求的改造】
 *    1. 核心数据（日期规则 / 票价表 / 团体票游客记录）全部改用【单链表】存储，
 *       查询、增加、删除、修改、排序、统计均为手写链表操作
 *    2. 数据管理明确分为两个对象：
 *       ① 日期规则数据（DateNode 链表 dateHead）——查询/增加/删除/修改/排序/统计
 *       ② 团体票数据（GuestNode 链表 guestHead，每结点是一位团体游客记录：
 *          姓名、入园日期、票型、出生日期、身高、年龄、票种、两日票价）
 *          ——批量录入/显示全部/按编号查询/插入/按编号删除/修改/排序/统计
 *    3. 支持用户在菜单中选择数据文件加载（不写死文件名），运行时可保存/读取文件
 *    4. 功能执行后统一给出成功/失败提示；菜单支持反复操作直至退出
 *    5. v3 原有的日历、推荐、自检等特色功能全部保留
 *
 *  【v3 相比 v2 的增强】
 *    1. 菜单式系统：单人购票 / 团体购票 / 票价日历 / 最优入园日推荐 /
 *                   特定日期一览 / 历年票价表 / 规则说明 / 程序自检
 *    2. 日期内核升级为"公历序列号"(Hinnant 算法)，可加减任意天数、算日期差，
 *       并与基姆拉尔森公式互相校验（见自检功能第 3 组）
 *    3. 输入全部改为"整行读取 + 手写解析"，支持 2026-10-18 / 2026/10/18 /
 *       2026.10.18 / 20261018 / today，杜绝 scanf 死循环
 *    4. 输出支持 UTF-8 中文宽度感知对齐，表格横平竖直
 *    5. 金额统一四舍五入到分(roundToCent)，避免浮点误差
 *    6. 内置自检(单元测试)，答辩可现场演示算法正确性
 *
 *  【数据文件格式】
 *  tickets.csv: type,start_date,end_date,tier,name
 *      type : holiday=已公布法定节假日, event=园区特殊活动,
 *             predict=预测节假日, workday=调休补班日(该周末按平日计)
 *      tier : 0=常规日  1=特别常规日  2=高峰日  3=特别高峰日
 *  prices.csv: 生效起日,生效止日,常规,特别常规,高峰,特别高峰,优惠价x4,折扣百分比,note
 *      优惠价填 0 表示该期无官方数字，程序按 全价 x 折扣率 估算
 *      （2016 年官方公布 280/375，直接采用，避免 370x0.75=277.5 的误差）
 *      折扣百分比可缺省，缺省 75（七五折）
 *  guests_saved.csv: 序号,姓名,入园日期,票型,出生日期,身高(米),年龄,票种,第一日票价,第二日票价
 *      即团体票数据管理的对象——团体票游客记录（GuestNode 单链表）
 *
 *  【票价类别与折扣（沿用题目规则）】
 *      婴幼儿(身高<=1.0米)免票；常规票全价；
 *      儿童(1.0<身高<=1.4米)、老年(>=65周岁)按优惠价或折扣价；
 *      二天连票 = 两天票价合计 x 0.95
 *
 *  【未来年份策略】
 *      已收录年份：按数据文件判定（holiday 精确 / predict 标注"[预测]"）
 *      未收录年份：只按 周末 + 暑期(7、8月) 判定，忽略未知的园区特别活动日并提示；
 *                  票价表取最新一期
 * ============================================================================
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define MAX_RECORDS   500      /* 数据文件最多容纳的记录条数 */
#define MAX_GUESTS    20       /* 团体购票最多人数 */
#define MAX_SCAN_DAYS 366      /* 最优入园日扫描窗口上限 */
#define SALE_WINDOW   90       /* 常规预售窗口(天)，超出仅提示不影响计算 */
#define DATA_FILE     "tickets.csv"
#define PRICE_FILE    "prices.csv"

/* 团体优惠：题目规则中无此项，默认关闭。置 1 可开启（10 人及以上额外 95 折） */
#define ENABLE_GROUP_DISCOUNT 0
#define GROUP_MIN_PERSONS     10
#define GROUP_DISCOUNT_RATE   0.95

/* ============================ 数据结构 ============================ */
typedef struct { int year, month, day; } Date;

typedef struct {                 /* tickets.csv 中的一条日期规则 */
    Date start, end;
    int  tier;                   /* 票价等级 0~3 */
    char type[16];               /* holiday / event / predict / workday */
    char name[64];
} DateRange;

typedef struct {                 /* prices.csv 中的一期票价表 */
    Date  start, end;
    int   price[4];              /* 成人全价：0常规 1特别常规 2高峰 3特别高峰 */
    int   child[4];              /* 儿童/老人优惠价；0 = 按 全价 x 折扣率 估算 */
    int   discount;              /* 折扣百分比，75 表示七五折 */
    char  note[64];
} PriceTable;

typedef struct {                 /* 一位团体票游客记录（团体票数据管理的对象） */
    char   name[20];             /* 姓名 */
    Date   entry;                /* 入园日期 */
    int    type;                 /* 票型：1 单日票  2 二天连票 */
    Date   birth;                /* 出生日期 */
    double height;               /* 身高（米） */
    int    age;                  /* 入园时周岁 */
    int    cat;                  /* 0免票 1常规 2儿童 3老年 */
    double p1, p2;               /* 第一日、第二日票价 */
} Guest;

typedef struct { Date d; int tier; double price; } DayInfo;  /* 最优入园日候选 */

/* ---- 单链表结点：核心数据全部以链表组织（课程设计硬性要求） ---- */
typedef struct DateNode {
    DateRange data;
    struct DateNode *next;
} DateNode;

typedef struct PriceNode {
    PriceTable data;
    struct PriceNode *next;
} PriceNode;

typedef struct GuestNode {
    Guest data;
    struct GuestNode *next;
} GuestNode;

DateNode  *dateHead = NULL;  int dbCount = 0;   /* 日期规则链表 */
PriceNode *priceHead = NULL; int ptCount = 0;   /* 票价表链表 */
GuestNode *guestHead = NULL; int guestCount = 0;/* 当前游客名单链表 */

const char *TIER_NAME[] = {"常规日", "特别常规日", "高峰日", "特别高峰日"};
const char *CAT_NAME[]  = {"婴幼儿", "常规票", "儿童票", "老年票"};
const char *WEEK_CN[]   = {"一", "二", "三", "四", "五", "六", "日"};
const char *TYPE_CN[]   = {"节假日", "园区活动", "预测", "调休补班"};
const char TIER_MARK[]  = {'.', '+', '*', '#'};

/* ============================ 通用工具 ============================ */
void trim(char *s) {
    int n = (int)strlen(s);
    while (n > 0 && (s[n-1] == '\n' || s[n-1] == '\r' || s[n-1] == ' ' || s[n-1] == '\t'))
        s[--n] = '\0';
}

/* 去掉 UTF-8 BOM：Windows 记事本保存的 csv 常带 EF BB BF 三个字节 */
void stripBom(char *s) {
    if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF)
        memmove(s, s + 3, strlen(s + 3) + 1);
}

/* 按逗号切分一行，返回字段个数（原串被就地改写，字段两侧空白一并去掉） */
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

/* ---- 公历序列号：日期 <-> "距 1970-01-01 的天数"（Hinnant 算法） ---- */
long daysFromCivil(Date d) {
    int y = d.year;
    unsigned m = (unsigned)d.month, day = (unsigned)d.day;
    long era; unsigned yoe, doy, doe;
    y -= (m <= 2);                                            /* 1、2 月当年 13、14 月 */
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = (unsigned)(y - era * 400);                          /* 年号 [0,399] */
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + day - 1;   /* 年内天数 [0,365] */
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;              /* 纪元内天数 */
    return era * 146097 + (long)doe - 719468;
}

Date civilFromDays(long z) {
    Date r;
    long era, Y, doy;
    unsigned doe, yoe, mp, D, M;
    z += 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = (unsigned)(z - era * 146097);
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    Y   = (long)yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp  = (5 * doy + 2) / 153;
    D   = doy - (153 * mp + 2) / 5 + 1;
    M   = mp + (mp < 10 ? 3 : -9);
    r.year = (int)(Y + (M <= 2)); r.month = (int)M; r.day = (int)D;
    return r;
}

Date addDays(Date d, int n)      { return civilFromDays(daysFromCivil(d) + n); }
Date nextDay(Date d)             { return addDays(d, 1); }
int  dateDiff(Date a, Date b)    { return (int)(daysFromCivil(b) - daysFromCivil(a)); }

/* 基姆拉尔森公式：0=周一 ... 6=周日 */
int weekday(Date d) {
    int y = d.year, m = d.month, day = d.day;
    if (m == 1 || m == 2) { m += 12; y--; }
    return (day + 2 * m + 3 * (m + 1) / 5 + y + y / 4 - y / 100 + y / 400) % 7;
}

/* 由序列号推导星期（0=周一），与上式互为校验 */
int weekdayFromSerial(Date d) {
    int w = (int)((daysFromCivil(d) + 3) % 7);
    return (w < 0) ? w + 7 : w;
}

const char *weekdayName(Date d) { return WEEK_CN[weekday(d)]; }

Date getToday(void) {
    Date t;
    time_t now = time(NULL);
    struct tm *p = localtime(&now);
    t.year = p->tm_year + 1900; t.month = p->tm_mon + 1; t.day = p->tm_mday;
    return t;
}

/* 周岁：生日未到则减 1 岁 */
int calcAge(Date birth, Date entry) {
    int a = entry.year - birth.year;
    if (entry.month < birth.month ||
        (entry.month == birth.month && entry.day < birth.day)) a--;
    return a;
}

/* ============================ 单链表基础操作 ============================ */
/* 头部插入日期规则结点 */
void dateListPush(DateRange r) {
    DateNode *p = (DateNode *)malloc(sizeof(DateNode));
    if (p == NULL) return;
    p->data = r; p->next = dateHead; dateHead = p; dbCount++;
}
/* 头部插入票价表结点 */
void priceListPush(PriceTable t) {
    PriceNode *p = (PriceNode *)malloc(sizeof(PriceNode));
    if (p == NULL) return;
    p->data = t; p->next = priceHead; priceHead = p; ptCount++;
}
/* 尾部追加游客结点 */
void guestListAppend(Guest g) {
    GuestNode *p = (GuestNode *)malloc(sizeof(GuestNode)), *q;
    if (p == NULL) return;
    p->data = g; p->next = NULL;
    if (guestHead == NULL) { guestHead = p; }
    else { for (q = guestHead; q->next != NULL; q = q->next); q->next = p; }
    guestCount++;
}
void guestListClear(void) {
    GuestNode *p = guestHead, *q;
    while (p) { q = p->next; free(p); p = q; }
    guestHead = NULL; guestCount = 0;
}
/* 按编号（从 1 开始）查找团体票游客结点 */
GuestNode *guestListAt(int index) {
    GuestNode *p = guestHead;
    int i;
    for (i = 1; p != NULL && i < index; i++) p = p->next;
    return p;
}
/* 在指定位置插入团体票游客结点：pos 取 1..guestCount+1（1 为头部，末尾为尾部） */
int guestListInsertAt(int pos, Guest g) {
    GuestNode *p = (GuestNode *)malloc(sizeof(GuestNode)), *q;
    int i;
    if (p == NULL) return 0;
    if (pos < 1 || pos > guestCount + 1) { free(p); return 0; }
    p->data = g; p->next = NULL;
    if (pos == 1) { p->next = guestHead; guestHead = p; }
    else {
        q = guestHead;
        for (i = 1; i < pos - 1; i++) q = q->next;
        p->next = q->next; q->next = p;
    }
    guestCount++;
    return 1;
}
/* 删除指定编号的团体票游客结点，成功返回 1 */
int guestListRemoveAt(int index) {
    GuestNode *p = guestHead, *prev = NULL;
    int i;
    for (i = 1; p != NULL && i < index; i++) { prev = p; p = p->next; }
    if (p == NULL) return 0;
    if (prev == NULL) guestHead = p->next; else prev->next = p->next;
    free(p); guestCount--; return 1;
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
/* 按编号查找日期规则结点（编号从 1 开始） */
DateNode *dateListAt(int index) {
    DateNode *p = dateHead;
    int i;
    for (i = 1; p != NULL && i < index; i++) p = p->next;
    return p;
}
/* 删除指定编号的结点，成功返回 1 */
int dateListRemoveAt(int index) {
    DateNode *p = dateHead, *prev = NULL;
    int i;
    for (i = 1; p != NULL && i < index; i++) { prev = p; p = p->next; }
    if (p == NULL) return 0;
    if (prev == NULL) dateHead = p->next; else prev->next = p->next;
    free(p); dbCount--; return 1;
}

/* ============================ 数据文件加载 / 保存 ============================ */
int loadData(const char *path) {
    FILE *fp = fopen(path, "r");
    char line[256];
    int loaded = 0;
    if (fp == NULL) {
        printf("[失败] 未找到 %s，将只按周末 / 暑期判定高峰日。\n", path);
        return 0;
    }
    while (fgets(line, sizeof(line), fp) != NULL) {
        char *f[8];
        int nf, y1, m1, d1, y2, m2, d2, tier;
        DateRange r;
        stripBom(line); trim(line);
        if (line[0] == '#' || line[0] == '\0') continue;      /* 注释与空行 */
        nf = splitCsv(line, f, 8);
        if (nf < 5 || strcmp(f[0], "type") == 0) continue;    /* 表头 */
        if (sscanf(f[1], "%d-%d-%d", &y1, &m1, &d1) != 3) continue;
        if (sscanf(f[2], "%d-%d-%d", &y2, &m2, &d2) != 3) continue;
        tier = atoi(f[3]);
        if (tier < 0 || tier > 3) tier = 0;                   /* 等级越界按常规日 */
        memset(&r, 0, sizeof(r));
        r.start.year = y1; r.start.month = m1; r.start.day = d1;
        r.end.year = y2; r.end.month = m2; r.end.day = d2;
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
        printf("[失败] 未找到 %s，将按 370 / 499 兜底计算。\n", path);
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
        if (sscanf(f[0], "%d-%d-%d", &y1, &m1, &d1) != 3) continue;   /* 表头在此淘汰 */
        if (sscanf(f[1], "%d-%d-%d", &y2, &m2, &d2) != 3) continue;
        memset(&t, 0, sizeof(t));
        t.start.year = y1; t.start.month = m1; t.start.day = d1;
        t.end.year = y2; t.end.month = m2; t.end.day = d2;
        for (i = 0; i < 4; i++) {
            t.price[i] = atoi(f[2 + i]);                      /* 成人全价 */
            t.child[i] = atoi(f[6 + i]);                      /* 优惠价，0 表示估算 */
        }
        t.discount = (nf >= 12) ? atoi(f[10]) : 0;            /* 折扣列可缺省 */
        if (t.discount <= 0 || t.discount > 100) t.discount = 75;
        strncpy(t.note, (nf >= 12) ? f[11] : ((nf >= 11) ? f[10] : ""), sizeof(t.note) - 1);
        priceListPush(t); loaded++;
    }
    fclose(fp);
    printf("[成功] 从 %s 加载 %d 期票价表。\n", path, loaded);
    return loaded;
}

/* 把日期规则链表写回文件（覆盖），保留表头与说明 */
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

/* 把团体票游客记录链表写入文件（团体票数据，字段与表头一致） */
int saveGuests(const char *path) {
    FILE *fp = fopen(path, "w");
    GuestNode *p;
    int i = 0;
    if (fp == NULL) { printf("[失败] 无法写入 %s。\n", path); return 0; }
    fprintf(fp, "序号,姓名,入园日期,票型,出生日期,身高(米),年龄,票种,第一日票价,第二日票价\n");
    for (p = guestHead; p != NULL; p = p->next) {
        i++;
        fprintf(fp, "%d,%s,%d-%02d-%02d,%d,%d-%02d-%02d,%.2f,%d,%d,%.2f,%.2f\n",
                i, p->data.name,
                p->data.entry.year, p->data.entry.month, p->data.entry.day, p->data.type,
                p->data.birth.year, p->data.birth.month, p->data.birth.day,
                p->data.height, p->data.age, p->data.cat, p->data.p1, p->data.p2);
    }
    fclose(fp);
    printf("[成功] 已保存 %d 位游客记录到 %s。\n", guestCount, path);
    return 1;
}

/* 从游客名单文件读取团体票游客记录（追加到 guestHead 链表） */
int loadGuests(const char *path) {
    FILE *fp = fopen(path, "r");
    char line[256];
    int loaded = 0;
    if (fp == NULL) { printf("[失败] 未找到 %s。\n", path); return 0; }
    while (fgets(line, sizeof(line), fp) != NULL) {
        char *f[12];
        int nf, y1, m1, d1, y2, m2, d2;
        Guest g;
        stripBom(line); trim(line);
        if (line[0] == '#' || line[0] == '\0') continue;
        nf = splitCsv(line, f, 12);
        if (nf < 10) continue;                              /* 跳过表头与缺列行 */
        if (sscanf(f[2], "%d-%d-%d", &y1, &m1, &d1) != 3) continue;   /* 入园日期 */
        if (sscanf(f[4], "%d-%d-%d", &y2, &m2, &d2) != 3) continue;   /* 出生日期 */
        memset(&g, 0, sizeof(g));
        strncpy(g.name, f[1], sizeof(g.name) - 1);
        g.entry.year = y1; g.entry.month = m1; g.entry.day = d1;
        g.type = atoi(f[3]);
        if (g.type != 2) g.type = 1;
        g.birth.year = y2; g.birth.month = m2; g.birth.day = d2;
        g.height = atof(f[5]);
        g.age = atoi(f[6]);
        g.cat = atoi(f[7]);
        if (g.cat < 0 || g.cat > 3) g.cat = 0;
        g.p1 = atof(f[8]);
        g.p2 = atof(f[9]);
        guestListAppend(g); loaded++;
    }
    fclose(fp);
    printf("[成功] 从 %s 读取 %d 位游客记录。\n", path, loaded);
    return loaded;
}

/* 统计加载结果：各类型条数、覆盖年份区间 */
void printLoadStats(void) {
    int n[4] = {0}, ymin = 9999, ymax = 0;
    char *names[4] = {"holiday", "event", "predict", "workday"};
    DateNode *p;
    if (dateHead == NULL) {
        printf("已加载日期规则：0 条（未找到或文件为空）\n");
    } else {
        for (p = dateHead; p != NULL; p = p->next) {
            int k;
            for (k = 0; k < 4; k++) if (strcmp(p->data.type, names[k]) == 0) n[k]++;
            if (p->data.start.year < ymin) ymin = p->data.start.year;
            if (p->data.end.year   > ymax) ymax = p->data.end.year;
        }
        printf("已加载日期规则：%d 条（节假日%d / 活动%d / 预测%d / 调休%d），覆盖 %d~%d 年\n",
               dbCount, n[0], n[1], n[2], n[3], ymin, ymax);
    }
    printf("已加载票价表：%d 期\n\n", ptCount);
}

/* ============================ 输入（整行读取，健壮） ============================ */
int readLine(char *buf, int size) {
    if (fgets(buf, size, stdin) == NULL) return 0;            /* EOF / 输入流关闭 */
    trim(buf);
    return 1;
}

void clearInput(void) {
    int c;
    while ((c = getchar()) != '\n' && c != EOF) ;
}

/* 解析日期：支持 2026-10-18 / 2026/10/18 / 2026.10.18 / 20261018 / today */
int parseDateStr(const char *s, Date *d) {
    int y, m, dd, i, len, allDigit = 1;
    if (strcmp(s, "today") == 0 || strcmp(s, "今天") == 0) { *d = getToday(); return 1; }
    len = (int)strlen(s);
    if (len == 8) {                                           /* 纯数字 20261018 */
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
        printf("    输入有误！支持：2026-10-18 / 2026/10/18 / 2026.10.18 / 20261018 / today\n");
    }
}

double inputHeight(void) {
    char buf[128];
    double h;
    for (;;) {
        printf("请输入身高(米): ");
        if (!readLine(buf, sizeof(buf))) { puts("(输入结束)"); exit(0); }
        if (sscanf(buf, "%lf", &h) == 1 && h > 0 && h <= 2.5) return h;
        printf("    身高输入有误，请输入 0~2.5 之间的数字，如 1.35\n");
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

/* ============================ 输出（UTF-8 宽度感知对齐） ============================ */
/* 计算显示宽度：中日韩全角字符占 2 列，ASCII 占 1 列 */
int u8Width(const char *s) {
    int w = 0, i = 0;
    while (s[i] != '\0') {
        unsigned char c = (unsigned char)s[i];
        long cp; int adv, wide;
        if      (c <  0x80) { cp = c; adv = 1; }
        else if (c >= 0xF0) { cp = ((long)(c & 0x07) << 18) | ((long)(s[i+1] & 0x3F) << 12) |
                                   ((long)(s[i+2] & 0x3F) << 6) | (s[i+3] & 0x3F); adv = 4; }
        else if (c >= 0xE0) { cp = ((long)(c & 0x0F) << 12) | ((long)(s[i+1] & 0x3F) << 6) |
                                   (s[i+2] & 0x3F); adv = 3; }
        else if (c >= 0xC0) { cp = ((long)(c & 0x1F) << 6) | (s[i+1] & 0x3F); adv = 2; }
        else                { cp = c; adv = 1; }
        wide = (cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) ||
               (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
               (cp >= 0xFE30 && cp <= 0xFE6F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
               (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x20000);
        w += wide ? 2 : 1;
        i += adv;
    }
    return w;
}

void printPad(const char *s, int width) {                 /* 左对齐 */
    int pad = width - u8Width(s);
    printf("%s", s);
    if (pad > 0) printf("%*s", pad, "");
}

void printPadRight(const char *s, int width) {            /* 右对齐 */
    int pad = width - u8Width(s);
    if (pad > 0) printf("%*s", pad, "");
    printf("%s", s);
}

void printSepLine(int cols[], int n) {
    int i, j;
    putchar('+');
    for (i = 0; i < n; i++) {
        for (j = 0; j < cols[i] + 2; j++) putchar('-');
        putchar('+');
    }
    putchar('\n');
}

void printCell(const char *s, int width) {
    putchar(' '); printPad(s, width); printf(" |");
}

void printCellRight(const char *s, int width) {
    putchar(' '); printPadRight(s, width); printf(" |");
}

void printRowStart(void) { putchar('|'); }   /* 行首竖线，与分隔线的 '+' 对齐 */

/* 四舍五入到分，避免 824.999999 这类浮点抖动 */
double roundToCent(double v) { return (double)(long long)(v * 100.0 + 0.5) / 100.0; }

/* ============================ 票价等级与价格 ============================ */
int hasDataForYear(int y) {
    DateNode *p;
    for (p = dateHead; p != NULL; p = p->next)
        if (p->data.start.year <= y && y <= p->data.end.year) return 1;
    return 0;
}

/* 判定等级：数据文件命中 > 周末 / 暑期。
   workday(调休补班日)命中时该周末按平日计；predict=1 表示命中项来自预测数据 */
int getTier(Date d, char *matched, int *predict) {
    DateNode *p;
    int t = 0, workdayHit = 0;
    long k = dateKey(d);
    matched[0] = '\0';
    *predict = 0;
    for (p = dateHead; p != NULL; p = p->next) {
        if (k < dateKey(p->data.start) || k > dateKey(p->data.end)) continue;
        if (strcmp(p->data.type, "workday") == 0) {
            workdayHit = 1;
            if (t == 0 && matched[0] == '\0') strcpy(matched, p->data.name);
            continue;
        }
        if (p->data.tier > t) {
            t = p->data.tier;
            strcpy(matched, p->data.name);
            *predict = (strcmp(p->data.type, "predict") == 0);
        }
    }
    if (t >= 3) return t;                                     /* 特别高峰日优先级最高 */
    if (!workdayHit && (weekday(d) == 5 || weekday(d) == 6) && t < 2) {
        t = 2; strcpy(matched, "周末"); *predict = 0;
    }
    if ((d.month == 7 || d.month == 8) && t < 2) {            /* 暑期 */
        t = 2; strcpy(matched, "暑期"); *predict = 0;
    }
    return t;
}

/* 取该日期适用的票价表；未收录则取最新一期，全无则内置开园两级票价 */
PriceTable getPriceTable(Date d, int *fallback) {
    PriceNode *p;
    long k = dateKey(d);
    PriceTable def;
    *fallback = 0;
    for (p = priceHead; p != NULL; p = p->next)
        if (k >= dateKey(p->data.start) && k <= dateKey(p->data.end)) return p->data;
    if (priceHead != NULL) { *fallback = 1; return priceHead->data; }  /* 头结点为最新一期 */
    memset(&def, 0, sizeof(def));
    def.price[0] = 370; def.price[1] = 370; def.price[2] = 499; def.price[3] = 499;
    def.child[0] = 280; def.child[1] = 280; def.child[2] = 375; def.child[3] = 375;
    def.discount = 75;
    strcpy(def.note, "内置兜底票价(开园两级)");
    *fallback = 1;
    return def;
}

/* cat: 0=免票 1=常规 2=儿童 3=老年 */
double dayPrice(int cat, int tier, PriceTable tab) {
    if (cat == 0) return 0;
    if (cat == 1) return (double)tab.price[tier];
    if (tab.child[tier] > 0) return (double)tab.child[tier];  /* 官方公布的优惠价 */
    return tab.price[tier] * tab.discount / 100.0;            /* 无官方数字则估算 */
}

int category(double height, int age) {
    if (height <= 1.0) return 0;
    if (age >= 65)     return 3;
    if (height <= 1.4) return 2;
    return 1;
}

/* 拼出"[预测]高峰日(国庆)"这样的说明串 */
void makeLabel(char *out, int tier, const char *name, int predict) {
    if (name[0]) sprintf(out, "%s%s(%s)", predict ? "[预测]" : "", TIER_NAME[tier], name);
    else         sprintf(out, "%s%s",     predict ? "[预测]" : "", TIER_NAME[tier]);
}

/* 拼出票种类别名：能查到官方优惠价就标"官方价"，否则标"7.5折" */
void makeCatLabel(char *out, int cat, PriceTable tab, int tier) {
    if (cat == 0) { sprintf(out, "%s(免票)", CAT_NAME[cat]); return; }
    if (cat == 1) { sprintf(out, "%s(全价)", CAT_NAME[cat]); return; }
    if (tab.child[tier] > 0) sprintf(out, "%s(官方价)", CAT_NAME[cat]);
    else sprintf(out, "%s(%.1f折)", CAT_NAME[cat], tab.discount / 10.0);
}

/* 订单号：SHDR + 入园日 + 当日流水号 */
void makeOrderId(char *out, Date entry, int seq) {
    sprintf(out, "SHDR%04d%02d%02d-%03d", entry.year, entry.month, entry.day, seq);
}

/* 预售窗口 / 过期提示 */
void checkSaleWindow(Date entry) {
    int diff = dateDiff(getToday(), entry);
    if (diff < 0)
        printf("[提示] 入园日期距今已过去 %d 天，结果仅供核对历史票价。\n", -diff);
    else if (diff > SALE_WINDOW)
        printf("[提示] 入园日期距今 %d 天，超出常规预售窗口(约 %d 天)，票价以官方公布为准。\n",
               diff, SALE_WINDOW);
}

/* ============================ 功能页 ============================ */
/* 打印某一天的完整票价信息（等级 + 价格） */
void printDayDetail(Date d, int cat, const char *tag) {
    PriceTable tab;
    int tier, pred, fb;
    char nm[64] = {0}, label[128] = {0};
    double p;
    tab  = getPriceTable(d, &fb);
    tier = getTier(d, nm, &pred);
    p    = roundToCent(dayPrice(cat, tier, tab));
    makeLabel(label, tier, nm, pred);
    printf("  %s %d-%02d-%02d 星期%s  ", tag, d.year, d.month, d.day, weekdayName(d));
    printPad(label, 20);
    printf(" 票价 %8.2f 元\n", p);
}

/* ---- 功能 1：单人购票 ---- */
void pageSingle(int *seq) {
    Date birth, entry, entry2;
    double height, p1 = 0, p2 = 0, total;
    int type, age, cat, t1, t2, pr1, pr2, fb1, fb2, custom;
    char n1[64] = {0}, n2[64] = {0}, label[128] = {0}, catLab[64] = {0}, oid[32] = {0};
    PriceTable tab1, tab2;

    printf("\n========== 单人购票计算 ==========\n");
    birth  = inputDate("请输入出生日期(yyyy-mm-dd): ");
    height = inputHeight();
    for (;;) {
        entry = inputDate("请输入入园日期(yyyy-mm-dd 或 today): ");
        if (dateCmp(entry, birth) >= 0) break;
        printf("    入园日期不能早于出生日期，请重新输入\n");
    }
    type = inputInt("请输入票的类型(1:单日票 2:二天连票): ", 1, 2);

    age  = calcAge(birth, entry);
    cat  = category(height, age);
    tab1 = getPriceTable(entry, &fb1);
    t1   = getTier(entry, n1, &pr1);
    p1   = roundToCent(dayPrice(cat, t1, tab1));
    total = p1;
    makeCatLabel(catLab, cat, tab1, t1);
    printf("\n游客信息：出生 %d-%02d-%02d，入园时 %d 周岁，身高 %.2f 米 → %s\n",
           birth.year, birth.month, birth.day, age, height, catLab);
    if (!hasDataForYear(entry.year))
        printf("[提示] %d 年节假日数据未收录，只按 周末 / 暑期 判定，忽略未知的园区活动日。\n",
               entry.year);
    checkSaleWindow(entry);
    if (fb1) printf("[提示] 该日期不在票价表收录区间内，按最新一期票价计算。\n");
    if (tab1.note[0]) printf("适用票价表：%s\n", tab1.note);

    printf("\n----- 票价明细 -----\n");
    printDayDetail(entry, cat, "入园日");

    if (type == 2) {                                     /* 二天连票 */
        entry2 = nextDay(entry);
        custom = inputYesNo("第二日默认取次日，是否自定义第二日？(y/N): ");
        if (custom) {
            for (;;) {
                entry2 = inputDate("请输入第二日入园日期(yyyy-mm-dd): ");
                if (dateCmp(entry2, entry) > 0) break;
                printf("    第二日必须晚于第一日，请重新输入\n");
            }
            printf("    [注] 自定义第二日为扩展功能，题目规则为连续两天。\n");
        }
        tab2 = getPriceTable(entry2, &fb2);
        t2   = getTier(entry2, n2, &pr2);
        p2   = roundToCent(dayPrice(cat, t2, tab2));
        printDayDetail(entry2, cat, "次日  ");
        total = roundToCent((p1 + p2) * 0.95);
        printf("  二天连票优惠：两日合计 %.2f x 0.95 = %.2f 元（省 %.2f 元）\n",
               p1 + p2, total, p1 + p2 - total);
    }

    printf("\n应付总票价: %.2f 元\n", total);
    makeOrderId(oid, entry, ++(*seq));
    printf("订单号: %s\n", oid);
}

/* ---- 团体票游客记录：按记录内的入园日期、票型、出生日期、身高重算年龄、票种与票价 ---- */
void guestCompute(Guest *g) {
    int fb, pr, t1, t2;
    PriceTable tab;
    Date d2;
    char nm[64] = {0};

    g->age = calcAge(g->birth, g->entry);
    g->cat = category(g->height, g->age);
    tab = getPriceTable(g->entry, &fb);
    t1  = getTier(g->entry, nm, &pr);
    g->p1 = roundToCent(dayPrice(g->cat, t1, tab));
    g->p2 = 0;
    if (g->type == 2) {
        d2  = nextDay(g->entry);
        tab = getPriceTable(d2, &fb);
        t2  = getTier(d2, nm, &pr);
        g->p2 = roundToCent(dayPrice(g->cat, t2, tab));
    }
}

/* ---- 录入一位团体票游客（姓名、出生日期、身高），并计算年龄/票种/两日票价 ---- */
Guest inputGuest(Date entry, int type) {
    Guest g;
    char line[128];
    memset(&g, 0, sizeof(g));
    g.entry = entry;
    g.type  = type;
    for (;;) {
        printf("    姓名: ");
        if (!readLine(line, sizeof(line))) { strcpy(line, "游客"); break; }
        if (line[0] != '\0') break;
        printf("    姓名不能为空，请重新输入\n");
    }
    strncpy(g.name, line, sizeof(g.name) - 1);
    for (;;) {
        g.birth = inputDate("    出生日期(yyyy-mm-dd): ");
        if (dateCmp(entry, g.birth) >= 0) break;
        printf("    出生日期不能晚于入园日期，请重新输入\n");
    }
    g.height = inputHeight();
    guestCompute(&g);
    return g;
}

/* ---- 功能 2：多人团体购票 ---- */
void pageGroup(int *seq) {
    GuestNode *gn, *g;
    Date entry, entry2;
    int n, i, type, fb, custom, dummy, tbase, pr;
    double sum1 = 0, sum2 = 0, total, saved = 0;
    PriceTable tab;
    char catLab[64] = {0}, oid[32] = {0}, nb[64] = {0};
    int cols[7];

    printf("\n========== 多人团体购票 ==========\n");
    n     = inputInt("请输入购票人数(1~20): ", 1, MAX_GUESTS);
    entry = inputDate("请输入入园日期(yyyy-mm-dd 或 today): ");
    type  = inputInt("请输入票的类型(1:单日票 2:二天连票): ", 1, 2);

    printf("\n----- 逐位录入游客信息 -----\n");
    guestListClear();                                    /* 清空上一轮名单 */
    for (i = 0; i < n; i++) {
        Guest one;
        printf("第 %d 位游客：\n", i + 1);
        one = inputGuest(entry, type);                   /* 姓名+出生日期+身高，并算年龄/票种/票价 */
        guestListAppend(one);
    }
    printf("[成功] 已录入 %d 位游客信息。\n", guestCount);

    tab    = getPriceTable(entry, &fb);
    tbase  = getTier(entry, nb, &pr);
    entry2 = nextDay(entry);
    if (type == 2) {
        custom = inputYesNo("第二日默认取次日，是否自定义第二日？(y/N): ");
        if (custom) {
            for (;;) {
                entry2 = inputDate("请输入第二日入园日期(yyyy-mm-dd): ");
                if (dateCmp(entry2, entry) > 0) break;
                printf("    第二日必须晚于第一日，请重新输入\n");
            }
        }
    }

    i = 0;
    for (gn = guestHead; gn != NULL; gn = gn->next) {    /* 遍历链表逐人计算 */
        PriceTable tb;
        int t1, t2, pr;
        i++;
        tb = getPriceTable(entry, &dummy);
        t1 = getTier(entry, nb, &pr);
        gn->data.p1 = roundToCent(dayPrice(gn->data.cat, t1, tb));
        if (type == 2) {
            tb = getPriceTable(entry2, &dummy);
            t2 = getTier(entry2, nb, &pr);
            gn->data.p2 = roundToCent(dayPrice(gn->data.cat, t2, tb));
        }
        sum1 += gn->data.p1;
        sum2 += gn->data.p2;
    }

    total = sum1 + sum2;
    if (type == 2) {                                     /* 二天连票 95 折 */
        total = roundToCent(total * 0.95);
        saved = sum1 + sum2 - total;
    }
#if ENABLE_GROUP_DISCOUNT
    if (n >= GROUP_MIN_PERSONS) {                        /* 扩展：团体额外优惠 */
        double before = total;
        total = roundToCent(total * GROUP_DISCOUNT_RATE);
        saved += before - total;
        printf("\n[扩展功能] 团体 %d 人及以上，额外享受 95 折（题目规则中无此项）\n",
               GROUP_MIN_PERSONS);
    }
#else
    printf("\n[注] 团体优惠为扩展功能，当前未启用，团体票价 = 各人票价之和。\n");
#endif

    cols[0] = 4; cols[1] = 10; cols[2] = 12; cols[3] = 6; cols[4] = 8; cols[5] = 14;
    cols[6] = (type == 2) ? 22 : 12;
    printf("\n----- 团体订单明细 -----\n");
    printSepLine(cols, 7);
    printRowStart();
    printCell("序号", cols[0]);     printCell("姓名", cols[1]);
    printCell("出生日期", cols[2]); printCell("年龄", cols[3]);
    printCell("身高", cols[4]);     printCell("票种", cols[5]);
    printCell((type == 2) ? "第一日/第二日(元)" : "票价(元)", cols[6]);
    printf("\n");
    printSepLine(cols, 7);
    i = 0;
    for (g = guestHead; g != NULL; g = g->next) {
        char tmp[64];
        sprintf(tmp, "%d", ++i);
        printRowStart();
        printCell(tmp, cols[0]);
        printCell(g->data.name, cols[1]);
        sprintf(tmp, "%d-%02d-%02d", g->data.birth.year, g->data.birth.month, g->data.birth.day);
        printCell(tmp, cols[2]);
        sprintf(tmp, "%d岁", g->data.age);      printCell(tmp, cols[3]);
        sprintf(tmp, "%.2fm", g->data.height);  printCell(tmp, cols[4]);
        makeCatLabel(catLab, g->data.cat, tab, tbase); printCell(catLab, cols[5]);
        if (type == 2) sprintf(tmp, "%.2f / %.2f", g->data.p1, g->data.p2);
        else           sprintf(tmp, "%.2f", g->data.p1);
        printCellRight(tmp, cols[6]);
        printf("\n");
    }
    printSepLine(cols, 7);
    printf("\n人数合计: %d 人 | 第一日小计: %.2f 元", n, sum1);
    if (type == 2) printf(" | 第二日小计: %.2f 元", sum2);
    printf("\n应付总额: %.2f 元", total);
    if (saved > 0) printf("（已优惠 %.2f 元）", saved);
    makeOrderId(oid, entry, ++(*seq));
    printf("\n订单号: %s\n", oid);
}

/* ---- 功能 3：票价日历 ---- */
void pageCalendar(void) {
    Date d, first;
    int y, m, i, col, ndays, cnt[4], tier, pred, fb;
    PriceTable tab;
    char nm[64] = {0};
    double sum = 0;

    printf("\n========== 票价日历 ==========\n");
    y = inputInt("请输入年份(1900~2100): ", 1900, 2100);
    m = inputInt("请输入月份(1~12): ", 1, 12);

    for (i = 0; i < 4; i++) cnt[i] = 0;
    first.year = y; first.month = m; first.day = 1;
    ndays = daysInMonth(y, m);

    printf("\n          %d 年 %d 月 票价日历（成人常规票）\n", y, m);
    printf("  日    一    二    三    四    五    六\n");
    col = (weekday(first) + 1) % 7;                      /* 换成"周日为第一列" */
    for (i = 0; i < col; i++) printf("      ");
    for (d = first, i = 1; i <= ndays; i++) {
        d.day = i;
        tier  = getTier(d, nm, &pred);
        cnt[tier]++;
        tab = getPriceTable(d, &fb);
        sum += tab.price[tier];
        printf("  %2d%c ", i, TIER_MARK[tier]);
        if (++col % 7 == 0) printf("\n");
    }
    if (col % 7 != 0) printf("\n");

    printf("\n图例：'.' 常规日   '+' 特别常规日   '*' 高峰日   '#' 特别高峰日\n");
    tab = getPriceTable(first, &fb);
    for (i = 0; i < 4; i++) {
        printf("      %c %s：%2d 天，成人 %.2f 元/天",
               TIER_MARK[i], TIER_NAME[i], cnt[i], (double)tab.price[i]);
        if (tab.child[i] > 0) printf("，优惠价 %.2f 元", (double)tab.child[i]);
        printf("\n");
    }
    printf("\n本月合计：成人单日票若天天入园共 %.2f 元（票价表：%s）\n", sum,
           tab.note[0] ? tab.note : "无");
    if (!hasDataForYear(y))
        printf("[提示] %d 年节假日未收录，日历中仅体现 周末 / 暑期 规则。\n", y);
}

/* ---- 功能 4：最优入园日推荐 ---- */
void pageBestDays(void) {
    DayInfo list[MAX_SCAN_DAYS];
    Date today, d;
    int days, i, j, n, tier, pred, fb, weekendOnly, show;
    PriceTable tab;
    char nm[64] = {0};
    double maxP;
    int cols[4];

    printf("\n========== 最优入园日推荐 ==========\n");
    days        = inputInt("扫描未来多少天(1~366): ", 1, MAX_SCAN_DAYS);
    weekendOnly = inputYesNo("是否只看周末？(y/N): ");

    today = getToday();
    n = 0;
    for (i = 0; i < days; i++) {
        d = addDays(today, i);
        if (weekendOnly && weekday(d) != 5 && weekday(d) != 6) continue;
        tab = getPriceTable(d, &fb);
        tier = getTier(d, nm, &pred);
        list[n].d = d; list[n].tier = tier; list[n].price = (double)tab.price[tier];
        n++;
    }
    if (n == 0) { printf("该条件下没有可推荐日期。\n"); return; }

    for (i = 1; i < n; i++) {                            /* 插入排序：价格升序 */
        DayInfo key = list[i];
        j = i - 1;
        while (j >= 0 && (list[j].price > key.price ||
               (list[j].price == key.price && dateCmp(list[j].d, key.d) > 0))) {
            list[j + 1] = list[j];
            j--;
        }
        list[j + 1] = key;
    }

    maxP = list[n - 1].price;
    show = (n < 8) ? n : 8;
    cols[0] = 12; cols[1] = 6; cols[2] = 14; cols[3] = 12;
    printf("\n----- 最便宜的 %d 天（扫描 %d 天，自 %d-%02d-%02d 起）-----\n",
           show, days, today.year, today.month, today.day);
    printSepLine(cols, 4);
    printRowStart();
    printCell("日期", cols[0]);     printCell("星期", cols[1]);
    printCell("票价等级", cols[2]); printCell("成人票价", cols[3]);
    printf("\n");
    printSepLine(cols, 4);
    for (i = 0; i < show; i++) {
        char tmp[64], lab[128];
        d = list[i].d;
        sprintf(tmp, "%d-%02d-%02d", d.year, d.month, d.day);
        printRowStart();
        printCell(tmp, cols[0]);
        sprintf(tmp, "星期%s", weekdayName(d)); printCell(tmp, cols[1]);
        makeLabel(lab, list[i].tier, "", 0);    printCell(lab, cols[2]);
        sprintf(tmp, "%.2f", list[i].price);    printCellRight(tmp, cols[3]);
        printf("\n");
    }
    printSepLine(cols, 4);
    printf("\n窗口内最高价 %.2f 元，选最便宜的一天每人可省 %.2f 元。\n",
           maxP, maxP - list[0].price);
    printf("（以上为成人常规票价格；儿童/老人按票价表折扣计算）\n");
}

/* ---- 功能 5：特定日期一览 ---- */
void pageListDates(void) {
    int y, i, n, cnt[4];
    DateRange *arr;
    DateNode *p;
    int cols[5];

    printf("\n========== 特定日期一览 ==========\n");
    y = inputInt("请输入要查询的年份: ", 1900, 2100);
    n = 0;
    for (p = dateHead; p != NULL; p = p->next)
        if (p->data.start.year <= y && y <= p->data.end.year) n++;
    if (n == 0) { printf("[失败] %d 年在数据文件中没有任何记录。\n", y); return; }
    arr = (DateRange *)malloc(sizeof(DateRange) * n);
    if (arr == NULL) { printf("[失败] 内存不足。\n"); return; }
    i = 0;
    for (p = dateHead; p != NULL; p = p->next)
        if (p->data.start.year <= y && y <= p->data.end.year) arr[i++] = p->data;

    for (i = 1; i < n; i++) {                            /* 插入排序：按起始日期 */
        DateRange key = arr[i];
        int j = i - 1;
        while (j >= 0 && dateCmp(arr[j].start, key.start) > 0) {
            arr[j + 1] = arr[j]; j--;
        }
        arr[j + 1] = key;
    }

    for (i = 0; i < 4; i++) cnt[i] = 0;
    cols[0] = 10; cols[1] = 12; cols[2] = 12; cols[3] = 6; cols[4] = 22;
    printf("\n----- %d 年共 %d 条特定日期记录 -----\n", y, n);
    printSepLine(cols, 5);
    printRowStart();
    printCell("类型", cols[0]); printCell("开始", cols[1]); printCell("结束", cols[2]);
    printCell("天数", cols[3]); printCell("等级 / 名称", cols[4]);
    printf("\n");
    printSepLine(cols, 5);
    for (i = 0; i < n; i++) {
        char tmp[64];
        DateRange r = arr[i];
        int which = 0;
        if (strcmp(r.type, "event") == 0)   which = 1;
        else if (strcmp(r.type, "predict") == 0) which = 2;
        else if (strcmp(r.type, "workday") == 0) which = 3;
        cnt[which]++;
        printRowStart();
        printCell(TYPE_CN[which], cols[0]);
        sprintf(tmp, "%d-%02d-%02d", r.start.year, r.start.month, r.start.day);
        printCell(tmp, cols[1]);
        sprintf(tmp, "%d-%02d-%02d", r.end.year, r.end.month, r.end.day);
        printCell(tmp, cols[2]);
        sprintf(tmp, "%d", dateDiff(r.start, r.end) + 1);
        printCellRight(tmp, cols[3]);
        if (which == 3) sprintf(tmp, "按平日计 %s", r.name);
        else            sprintf(tmp, "%s %s", TIER_NAME[r.tier], r.name);
        printCell(tmp, cols[4]);
        printf("\n");
    }
    printSepLine(cols, 5);
    printf("\n统计：节假日 %d 条 / 园区活动 %d 条 / 预测 %d 条 / 调休补班 %d 条\n",
           cnt[0], cnt[1], cnt[2], cnt[3]);
    if (!hasDataForYear(y)) printf("[提示] %d 年未收录，程序将只按周末 / 暑期判定。\n", y);
    free(arr);
}

/* ---- 功能 6：历年票价表一览 ---- */
void pagePriceTables(void) {
    PriceNode *p;
    int j;
    int cols[7];

    printf("\n========== 历年票价表一览 ==========\n");
    if (priceHead == NULL) { printf("[失败] 未加载到票价数据。\n"); return; }
    cols[0] = 12; cols[1] = 12; cols[2] = 8; cols[3] = 10; cols[4] = 8;
    cols[5] = 10; cols[6] = 16;
    printSepLine(cols, 7);
    printRowStart();
    printCell("生效起", cols[0]);   printCell("生效止", cols[1]);
    printCell("常规日", cols[2]);   printCell("特别常规", cols[3]);
    printCell("高峰日", cols[4]);   printCell("特别高峰", cols[5]);
    printCell("优惠口径", cols[6]);
    printf("\n");
    printSepLine(cols, 7);
    for (p = priceHead; p != NULL; p = p->next) {
        char tmp[96];
        sprintf(tmp, "%d-%02d-%02d", p->data.start.year, p->data.start.month, p->data.start.day);
        printRowStart();
        printCell(tmp, cols[0]);
        sprintf(tmp, "%d-%02d-%02d", p->data.end.year, p->data.end.month, p->data.end.day);
        printCell(tmp, cols[1]);
        for (j = 0; j < 4; j++) {
            sprintf(tmp, "%d", p->data.price[j]);
            printCellRight(tmp, cols[2 + j]);
        }
        if (p->data.child[0] > 0) sprintf(tmp, "官方价%d元/%.1f折", p->data.child[0], p->data.discount / 10.0);
        else                      sprintf(tmp, "估算%.1f折", p->data.discount / 10.0);
        printCell(tmp, cols[6]);
        printf("\n");
    }
    printSepLine(cols, 7);
    printf("\n各期备注：\n");
    for (p = priceHead; p != NULL; p = p->next)
        printf("  %d-%02d-%02d ~ %d-%02d-%02d：%s\n",
               p->data.start.year, p->data.start.month, p->data.start.day,
               p->data.end.year, p->data.end.month, p->data.end.day, p->data.note);
    printf("\n说明：优惠价列填 0 的期次没有官方数字，程序按 全价 x 折扣率 估算；\n");
    printf("      2016 年开园时官方公布儿童/老人 280（平日）、375（高峰日），已直接采用。\n");
}

/* ---- 功能 7：规则说明 ---- */
void pageRules(void) {
    printf("\n========== 购票规则说明 ==========\n");
    printf("\n【一、题目给定的规则（2016 开园票价口径）】\n");
    printf("  1. 平日票 370 元，高峰日票 499 元\n");
    printf("  2. 高峰日 = 节假日 / 周末 / 暑期(7、8 月)\n");
    printf("  3. 常规票：身高 1.4 米以上且 65 周岁以下，全价\n");
    printf("  4. 儿童票：身高 1.0~1.4 米；老年票：65 周岁及以上；均按优惠价或七五折\n");
    printf("  5. 婴幼儿：身高不超过 1.0 米，免票\n");
    printf("  6. 二天连票：两天票价合计 x 0.95\n");
    printf("\n【二、程序的处理顺序（先分等级，再查价格）】\n");
    printf("  第一步：算周岁（生日未到减 1 岁）\n");
    printf("  第二步：按身高与年龄判定票种（免票 > 老年 > 儿童 > 常规）\n");
    printf("  第三步：查 tickets.csv 判定票价等级\n");
    printf("          特别高峰日(3) > 数据文件命中 > 周末 > 暑期 > 常规日(0)\n");
    printf("          命中 workday(调休补班日)时，该周末按平日计\n");
    printf("  第四步：查 prices.csv 取该日期所属期次的票价\n");
    printf("  第五步：套用优惠价与二天连票折扣\n");
    printf("\n【三、关于实际票价】\n");
    printf("  题目表格是 2016 年 6 月开园时的两级票价，上海迪士尼已多次调价，\n");
    printf("  现行体系为常规日 475 元 ~ 特别高峰日 799 元（见『历年票价表』功能）。\n");
    printf("  本程序按入园日期自动选用当期票价，既能还原作业答案，也能算现在的价格。\n");
    printf("\n【四、未来年份的处理】\n");
    printf("  已收录年份：按数据文件精确判定；预测年份：type=predict，标注 [预测]\n");
    printf("  未收录年份：只按 周末 / 暑期 判定，忽略未知的园区特别活动日并提示\n");
    printf("  调休补班安排每年 11 月才公布，无法预测，故未收录年份不含此项\n");
    printf("\n【五、数据文件维护】\n");
    printf("  新增节假日或活动：往 tickets.csv 追加一行，程序无需重新编译；\n");
    printf("  调整票价或折扣  ：修改 prices.csv 对应行即可。\n");
}

/* ==================== 基本功能：查询 / 增加 / 删除 / 修改 / 排序 / 统计 ==================== */
/* ---- 功能 9：查询日期规则（支持按名称/类型/编号查询，输出"未找到"提示） ---- */
void pageQueryDates(void) {
    char key[64];
    int by, found = 0, i;
    DateNode *p;
    int cols[6];

    printf("\n========== 查询日期规则 ==========\n");
    printf("  1-按名称关键字   2-按类型   3-按编号\n");
    by = inputInt("请选择查询方式(1~3): ", 1, 3);
    if (by == 3) {
        printf("记录编号范围：1~%d\n", dbCount);
        i = inputInt("请输入编号: ", 1, dbCount > 0 ? dbCount : 1);
        p = dateListAt(i);
        if (p == NULL) { printf("[失败] 未找到编号为 %d 的记录。\n", i); return; }
        p = p->next ? NULL : p;  /* 单独展示，下面用临时指针 */
        cols[0] = 6; cols[1] = 12; cols[2] = 12; cols[3] = 10; cols[4] = 10; cols[5] = 24;
        printSepLine(cols, 6);
        printRowStart(); printCell("编号", cols[0]); printCell("类型", cols[1]);
        printCell("开始", cols[2]); printCell("结束", cols[3]);
        printCell("等级", cols[4]); printCell("名称", cols[5]); printf("\n");
        printSepLine(cols, 6);
        {
            char tmp[64];
            DateRange r = dateListAt(i)->data;
            sprintf(tmp, "%d", i); printRowStart(); printCell(tmp, cols[0]);
            printCell(r.type, cols[1]);
            sprintf(tmp, "%d-%02d-%02d", r.start.year, r.start.month, r.start.day); printCell(tmp, cols[2]);
            sprintf(tmp, "%d-%02d-%02d", r.end.year, r.end.month, r.end.day); printCell(tmp, cols[3]);
            printCell(TIER_NAME[r.tier], cols[4]); printCell(r.name, cols[5]); printf("\n");
        }
        printSepLine(cols, 6);
        printf("[成功] 找到 1 条记录。\n");
        return;
    }
    printf("请输入关键字: ");
    if (!readLine(key, sizeof(key))) return;
    if (key[0] == '\0') { printf("[失败] 关键字不能为空。\n"); return; }
    cols[0] = 6; cols[1] = 12; cols[2] = 12; cols[3] = 10; cols[4] = 10; cols[5] = 24;
    printSepLine(cols, 6);
    printRowStart(); printCell("编号", cols[0]); printCell("类型", cols[1]);
    printCell("开始", cols[2]); printCell("结束", cols[3]);
    printCell("等级", cols[4]); printCell("名称", cols[5]); printf("\n");
    printSepLine(cols, 6);
    i = 0;
    for (p = dateHead; p != NULL; p = p->next) {
        int hit = (by == 1) ? (strstr(p->data.name, key) != NULL)
                            : (strcmp(p->data.type, key) == 0);
        if (!hit) continue;
        char tmp[64];
        i++; found++;
        sprintf(tmp, "%d", i); printRowStart(); printCell(tmp, cols[0]);
        printCell(p->data.type, cols[1]);
        sprintf(tmp, "%d-%02d-%02d", p->data.start.year, p->data.start.month, p->data.start.day); printCell(tmp, cols[2]);
        sprintf(tmp, "%d-%02d-%02d", p->data.end.year, p->data.end.month, p->data.end.day); printCell(tmp, cols[3]);
        printCell(TIER_NAME[p->data.tier], cols[4]); printCell(p->data.name, cols[5]); printf("\n");
    }
    printSepLine(cols, 6);
    if (found == 0) printf("[失败] 未找到匹配的记录（关键字：%s）。\n", key);
    else printf("[成功] 找到 %d 条记录。\n", found);
}

/* ---- 功能 10：增加日期规则 ---- */
void pageAddDate(void) {
    DateRange r;
    char line[128];
    printf("\n========== 增加日期规则 ==========\n");
    printf("类型(holiday/event/predict/workday): ");
    if (!readLine(line, sizeof(line))) return;
    strncpy(r.type, line, sizeof(r.type) - 1);
    if (strcmp(r.type, "holiday") && strcmp(r.type, "event") &&
        strcmp(r.type, "predict") && strcmp(r.type, "workday")) {
        printf("[失败] 类型非法，应为 holiday/event/predict/workday。\n"); return;
    }
    r.start = inputDate("开始日期: ");
    r.end   = inputDate("结束日期: ");
    if (dateCmp(r.start, r.end) > 0) {
        printf("[失败] 开始日期晚于结束日期，增加失败。\n"); return;
    }
    r.tier = inputInt("票价等级(0~3): ", 0, 3);
    printf("名称: ");
    if (!readLine(line, sizeof(line))) return;
    strncpy(r.name, line, sizeof(r.name) - 1);
    dateListPush(r);
    printf("[成功] 已增加记录：%s %d-%02d-%02d ~ %d-%02d-%02d（当前共 %d 条）。\n",
           r.name, r.start.year, r.start.month, r.start.day,
           r.end.year, r.end.month, r.end.day, dbCount);
}

/* ---- 功能 11：删除日期规则 ---- */
void pageDeleteDate(void) {
    int i;
    DateNode *p;
    printf("\n========== 删除日期规则 ==========\n");
    if (dateHead == NULL) { printf("[失败] 链表为空，无可删除记录。\n"); return; }
    printf("当前共 %d 条记录，编号 1~%d\n", dbCount, dbCount);
    i = inputInt("请输入要删除的编号: ", 1, dbCount);
    p = dateListAt(i);
    if (p == NULL) { printf("[失败] 编号不存在。\n"); return; }
    printf("待删除：%s | %s | %d-%02d-%02d ~ %d-%02d-%02d\n",
           p->data.name, p->data.type, p->data.start.year, p->data.start.month, p->data.start.day,
           p->data.end.year, p->data.end.month, p->data.end.day);
    if (!inputYesNo("确认删除？(y/N): ")) { printf("[失败] 已取消删除。\n"); return; }
    if (dateListRemoveAt(i)) printf("[成功] 删除完成，当前剩余 %d 条记录。\n", dbCount);
    else printf("[失败] 删除失败。\n");
}

/* ---- 功能 12：修改日期规则 ---- */
void pageModifyDate(void) {
    int i, field;
    DateNode *p;
    char line[128];
    printf("\n========== 修改日期规则 ==========\n");
    if (dateHead == NULL) { printf("[失败] 链表为空，无可修改记录。\n"); return; }
    printf("当前共 %d 条记录，编号 1~%d\n", dbCount, dbCount);
    i = inputInt("请输入要修改的编号: ", 1, dbCount);
    p = dateListAt(i);
    if (p == NULL) { printf("[失败] 编号不存在。\n"); return; }
    printf("当前记录：%s | %s | 等级%d | %d-%02d-%02d ~ %d-%02d-%02d\n",
           p->data.name, p->data.type, p->data.tier,
           p->data.start.year, p->data.start.month, p->data.start.day,
           p->data.end.year, p->data.end.month, p->data.end.day);
    printf("  1-名称  2-类型  3-等级  4-开始日期  5-结束日期\n");
    field = inputInt("请选择修改字段(1~5): ", 1, 5);
    switch (field) {
    case 1:
        printf("新名称: ");
        if (!readLine(line, sizeof(line))) return;
        strncpy(p->data.name, line, sizeof(p->data.name) - 1); break;
    case 2:
        printf("新类型(holiday/event/predict/workday): ");
        if (!readLine(line, sizeof(line))) return;
        if (strcmp(line,"holiday") && strcmp(line,"event") &&
            strcmp(line,"predict") && strcmp(line,"workday")) {
            printf("[失败] 类型非法，未修改。\n"); return;
        }
        strncpy(p->data.type, line, sizeof(p->data.type) - 1); break;
    case 3:
        p->data.tier = inputInt("新等级(0~3): ", 0, 3); break;
    case 4:
        p->data.start = inputDate("新开始日期: ");
        if (dateCmp(p->data.start, p->data.end) > 0) {
            printf("[失败] 开始日期不能晚于结束日期，未修改。\n"); return;
        }
        break;
    case 5:
        p->data.end = inputDate("新结束日期: ");
        if (dateCmp(p->data.start, p->data.end) > 0) {
            printf("[失败] 结束日期不能早于开始日期，未修改。\n"); return;
        }
        break;
    }
    printf("[成功] 修改完成：%s | %s | 等级%d | %d-%02d-%02d ~ %d-%02d-%02d\n",
           p->data.name, p->data.type, p->data.tier,
           p->data.start.year, p->data.start.month, p->data.start.day,
           p->data.end.year, p->data.end.month, p->data.end.day);
}

/* ---- 功能 13：对单链表排序（冒泡/交换结点数据） ---- */
void pageSortDates(void) {
    int by, swapped, i;
    DateNode *p, *q;
    printf("\n========== 日期规则排序 ==========\n");
    printf("  1-按开始日期  2-按等级  3-按类型\n");
    by = inputInt("请选择排序字段(1~3): ", 1, 3);
    for (p = dateHead; p != NULL; p = p->next) {
        for (q = p->next; q != NULL; q = q->next) {
            int less;
            if      (by == 1) less = dateCmp(p->data.start, q->data.start) > 0;
            else if (by == 2) less = (p->data.tier < q->data.tier);
            else              less = (strcmp(p->data.type, q->data.type) > 0);
            if (less) { DateRange tmp = p->data; p->data = q->data; q->data = tmp; swapped = 1; }
        }
    }
    (void)swapped;
    printf("[成功] 已按%s对 %d 条记录排序（链表结点数据交换）。\n",
           by == 1 ? "开始日期" : (by == 2 ? "等级" : "类型"), dbCount);
    i = 0;
    for (p = dateHead; p != NULL && i < 10; p = p->next, i++)
        printf("  %2d. %-10s %-10s 等级%d %s\n", i + 1, p->data.type,
               TIER_NAME[p->data.tier], p->data.tier, p->data.name);
    if (dbCount > 10) printf("  ... 其余 %d 条省略\n", dbCount - 10);
}

/* ---- 功能 14：统计（按类型、按等级、按年份） ---- */
void pageStatistics(void) {
    int cntType[4] = {0}, cntTier[4] = {0}, y, cntYear = 0;
    char *types[4] = {"holiday", "event", "predict", "workday"};
    DateNode *p;
    printf("\n========== 数据统计 ==========\n");
    if (dateHead == NULL) { printf("[失败] 无数据可统计。\n"); return; }
    y = inputInt("请输入要单独统计的年份: ", 1900, 2100);
    for (p = dateHead; p != NULL; p = p->next) {
        int k;
        for (k = 0; k < 4; k++) {
            if (strcmp(p->data.type, types[k]) == 0) cntType[k]++;
            if (p->data.tier == k) cntTier[k]++;
        }
        if (p->data.start.year <= y && y <= p->data.end.year) cntYear++;
    }
    printf("\n-- 按类型 --\n");
    printf("  节假日(holiday)  : %d 条\n", cntType[0]);
    printf("  园区活动(event)  : %d 条\n", cntType[1]);
    printf("  预测日期(predict): %d 条\n", cntType[2]);
    printf("  调休补班(workday): %d 条\n", cntType[3]);
    printf("\n-- 按票价等级 --\n");
    for (y = 0; y < 4; y++) printf("  %s: %d 条\n", TIER_NAME[y], cntTier[y]);
    printf("\n-- 总计 --\n  日期规则 %d 条，票价表 %d 期，当前游客名单 %d 人\n",
           dbCount, ptCount, guestCount);
    printf("[成功] 统计完成。\n");
}

/* ==================== 团体票数据管理（对象：GuestNode 团体游客记录链表 guestHead） ==================== */
/* 打印团体游客表格表头与分隔线（9 列：编号 姓名 入园日期 票型 出生日期 年龄 身高 票种 票价） */
static void guestTableHead(int cols[]) {
    printSepLine(cols, 9);
    printRowStart();
    printCell("编号", cols[0]); printCell("姓名", cols[1]); printCell("入园日期", cols[2]);
    printCell("票型", cols[3]); printCell("出生日期", cols[4]); printCell("年龄", cols[5]);
    printCell("身高", cols[6]); printCell("票种", cols[7]); printCell("票价(元)", cols[8]);
    printf("\n");
    printSepLine(cols, 9);
}

/* 打印一位团体票游客记录（按记录自身入园日期取票价表/等级，生成票种标签） */
static void guestTableRow(int no, const Guest *g, int cols[]) {
    char tmp[64], catLab[64] = {0}, nm[64] = {0};
    int fb, pr, tbase;
    PriceTable tab = getPriceTable(g->entry, &fb);
    tbase = getTier(g->entry, nm, &pr);
    printRowStart();
    sprintf(tmp, "%d", no); printCell(tmp, cols[0]);
    printCell(g->name, cols[1]);
    sprintf(tmp, "%d-%02d-%02d", g->entry.year, g->entry.month, g->entry.day); printCell(tmp, cols[2]);
    printCell(g->type == 2 ? "二天连票" : "单日票", cols[3]);
    sprintf(tmp, "%d-%02d-%02d", g->birth.year, g->birth.month, g->birth.day); printCell(tmp, cols[4]);
    sprintf(tmp, "%d岁", g->age); printCell(tmp, cols[5]);
    sprintf(tmp, "%.2fm", g->height); printCell(tmp, cols[6]);
    makeCatLabel(catLab, g->cat, tab, tbase); printCell(catLab, cols[7]);
    if (g->type == 2) sprintf(tmp, "%.2f / %.2f", g->p1, g->p2);
    else              sprintf(tmp, "%.2f", g->p1);
    printCellRight(tmp, cols[8]);
    printf("\n");
}

/* ---- 团体票数据管理 1：批量录入团体游客（追加到链表尾部） ---- */
void pageGuestBuild(void) {
    Date entry;
    int n, type, i;
    printf("\n========== 批量录入团体游客 ==========\n");
    n = inputInt("请输入本次录入人数(1~20): ", 1, MAX_GUESTS);
    entry = inputDate("请输入入园日期(yyyy-mm-dd 或 today): ");
    type = inputInt("请输入票的类型(1:单日票 2:二天连票): ", 1, 2);
    for (i = 0; i < n; i++) {
        Guest g;
        printf("第 %d 位游客：\n", i + 1);
        g = inputGuest(entry, type);
        guestListAppend(g);
    }
    printf("[成功] 已录入 %d 位游客记录，名单中共 %d 位。\n", n, guestCount);
}

/* ---- 团体票数据管理 2：显示全部团体游客 ---- */
void pageGuestList(void) {
    int cols[9] = {4, 10, 12, 8, 12, 5, 7, 14, 20};
    GuestNode *p;
    int i = 0;
    printf("\n========== 显示全部团体游客 ==========\n");
    if (guestHead == NULL) { printf("[提示] 当前没有团体票游客记录，可先批量录入或使用团体购票。\n"); return; }
    printf("当前共 %d 位游客：\n", guestCount);
    guestTableHead(cols);
    for (p = guestHead; p != NULL; p = p->next) guestTableRow(++i, &p->data, cols);
    printSepLine(cols, 9);
    printf("[成功] 已显示 %d 位游客记录。\n", guestCount);
}

/* ---- 团体票数据管理 3：按编号 / 姓名关键字 / 票种查询 ---- */
void pageGuestQuery(void) {
    int cols[9] = {4, 10, 12, 8, 12, 5, 7, 14, 20};
    int by, i = 0, found = 0, catKey = -1;
    char key[64] = {0};
    GuestNode *p;
    printf("\n========== 查询团体票游客 ==========\n");
    if (guestHead == NULL) { printf("[失败] 当前没有团体票游客记录。\n"); return; }
    printf("  1-按编号   2-按姓名关键字   3-按票种\n");
    by = inputInt("请选择查询方式(1~3): ", 1, 3);
    if (by == 1) {
        printf("记录编号范围：1~%d\n", guestCount);
        i = inputInt("请输入编号: ", 1, guestCount);
        p = guestListAt(i);
        if (p == NULL) { printf("[失败] 未找到编号为 %d 的记录。\n", i); return; }
        guestTableHead(cols);
        guestTableRow(i, &p->data, cols);
        printSepLine(cols, 9);
        printf("[成功] 找到 1 条记录。\n");
        return;
    }
    if (by == 2) {
        printf("请输入姓名关键字: ");
        if (!readLine(key, sizeof(key))) return;
        if (key[0] == '\0') { printf("[失败] 关键字不能为空。\n"); return; }
    } else {
        catKey = inputInt("请输入票种编号(0免票 1常规 2儿童 3老年): ", 0, 3);
    }
    guestTableHead(cols);
    for (p = guestHead; p != NULL; p = p->next) {
        int hit;
        i++;
        hit = (by == 2) ? (strstr(p->data.name, key) != NULL) : (p->data.cat == catKey);
        if (!hit) continue;
        guestTableRow(i, &p->data, cols);
        found++;
    }
    printSepLine(cols, 9);
    if (found == 0) {
        if (by == 2) printf("[失败] 未找到匹配的记录（关键字：%s）。\n", key);
        else         printf("[失败] 未找到票种为 %s 的记录。\n", CAT_NAME[catKey]);
    } else {
        printf("[成功] 找到 %d 条记录。\n", found);
    }
}

/* ---- 团体票数据管理 4：在指定位置插入一位团体游客 ---- */
void pageGuestInsert(void) {
    int pos, type;
    Date entry;
    Guest g;
    printf("\n========== 插入团体票游客 ==========\n");
    printf("当前共 %d 位游客，可插入位置 1~%d（1 为头部，末尾为尾部）\n", guestCount, guestCount + 1);
    pos = inputInt("请输入插入位置: ", 1, guestCount + 1);
    entry = inputDate("请输入入园日期(yyyy-mm-dd 或 today): ");
    type = inputInt("请输入票的类型(1:单日票 2:二天连票): ", 1, 2);
    printf("第 %d 位游客：\n", pos);
    g = inputGuest(entry, type);
    if (guestListInsertAt(pos, g)) printf("[成功] 已插入到第 %d 位，当前共 %d 位游客。\n", pos, guestCount);
    else printf("[失败] 插入失败（位置不合法或内存不足）。\n");
}

/* ---- 团体票数据管理 5：按编号删除团体游客 ---- */
void pageGuestDelete(void) {
    int i;
    GuestNode *p;
    printf("\n========== 删除团体票游客 ==========\n");
    if (guestHead == NULL) { printf("[失败] 链表为空，无可删除记录。\n"); return; }
    printf("当前共 %d 位游客，编号 1~%d\n", guestCount, guestCount);
    i = inputInt("请输入要删除的编号: ", 1, guestCount);
    p = guestListAt(i);
    if (p == NULL) { printf("[失败] 编号不存在。\n"); return; }
    printf("待删除：%s | 入园 %d-%02d-%02d | 出生 %d-%02d-%02d | 身高 %.2fm | 第一日票价 %.2f 元\n",
           p->data.name, p->data.entry.year, p->data.entry.month, p->data.entry.day,
           p->data.birth.year, p->data.birth.month, p->data.birth.day,
           p->data.height, p->data.p1);
    if (!inputYesNo("确认删除？(y/N): ")) { printf("[失败] 已取消删除。\n"); return; }
    if (guestListRemoveAt(i)) printf("[成功] 删除完成，当前剩余 %d 位游客。\n", guestCount);
    else printf("[失败] 删除失败。\n");
}

/* ---- 团体票数据管理 6：修改团体游客信息（改后自动重算年龄/票种/票价） ---- */
void pageGuestModify(void) {
    int i, field;
    char line[128];
    GuestNode *p;
    printf("\n========== 修改团体票游客信息 ==========\n");
    if (guestHead == NULL) { printf("[失败] 链表为空，无可修改记录。\n"); return; }
    printf("当前共 %d 位游客，编号 1~%d\n", guestCount, guestCount);
    i = inputInt("请输入要修改的编号: ", 1, guestCount);
    p = guestListAt(i);
    if (p == NULL) { printf("[失败] 编号不存在。\n"); return; }
    printf("当前记录：%s | 入园 %d-%02d-%02d | %s | 出生 %d-%02d-%02d | 身高 %.2fm\n",
           p->data.name, p->data.entry.year, p->data.entry.month, p->data.entry.day,
           p->data.type == 2 ? "二天连票" : "单日票",
           p->data.birth.year, p->data.birth.month, p->data.birth.day, p->data.height);
    printf("  1-姓名  2-入园日期  3-票型  4-出生日期  5-身高\n");
    field = inputInt("请选择要修改的字段(1~5): ", 1, 5);
    if (field == 1) {
        for (;;) {
            printf("新姓名: ");
            if (!readLine(line, sizeof(line))) { printf("[失败] 未修改。\n"); return; }
            if (line[0] != '\0') break;
            printf("    姓名不能为空，请重新输入\n");
        }
        strncpy(p->data.name, line, sizeof(p->data.name) - 1);
        p->data.name[sizeof(p->data.name) - 1] = '\0';
    } else if (field == 2) {
        Date nd = inputDate("新入园日期(yyyy-mm-dd 或 today): ");
        if (dateCmp(nd, p->data.birth) < 0) { printf("[失败] 入园日期不能早于出生日期，未修改。\n"); return; }
        p->data.entry = nd;
    } else if (field == 3) {
        p->data.type = inputInt("新票型(1:单日票 2:二天连票): ", 1, 2);
    } else if (field == 4) {
        Date nb = inputDate("新出生日期(yyyy-mm-dd): ");
        if (dateCmp(nb, p->data.entry) > 0) { printf("[失败] 出生日期不能晚于入园日期，未修改。\n"); return; }
        p->data.birth = nb;
    } else {
        p->data.height = inputHeight();
    }
    guestCompute(&p->data);
    printf("[成功] 修改完成：%s | 入园 %d-%02d-%02d | %s | 出生 %d-%02d-%02d | %d岁 | %.2fm | 票种 %s\n",
           p->data.name, p->data.entry.year, p->data.entry.month, p->data.entry.day,
           p->data.type == 2 ? "二天连票" : "单日票",
           p->data.birth.year, p->data.birth.month, p->data.birth.day,
           p->data.age, p->data.height, CAT_NAME[p->data.cat]);
    printf("        第一日票价 %.2f 元 | 第二日票价 %.2f 元\n", p->data.p1, p->data.p2);
}

/* ---- 团体票数据管理 7：按第一日票价 / 年龄 / 姓名对链表排序 ---- */
void pageGuestSort(void) {
    int by, swapped = 0, i = 0;
    GuestNode *p, *q;
    printf("\n========== 团体票数据排序 ==========\n");
    if (guestHead == NULL) { printf("[失败] 当前没有团体票游客记录。\n"); return; }
    printf("  1-按第一日票价降序   2-按年龄降序   3-按姓名升序\n");
    by = inputInt("请选择排序字段(1~3): ", 1, 3);
    for (p = guestHead; p != NULL; p = p->next) {
        for (q = p->next; q != NULL; q = q->next) {
            int less;
            if      (by == 1) less = (p->data.p1 < q->data.p1);
            else if (by == 2) less = (p->data.age < q->data.age);
            else              less = (strcmp(p->data.name, q->data.name) > 0);
            if (less) { Guest tmp = p->data; p->data = q->data; q->data = tmp; swapped = 1; }
        }
    }
    (void)swapped;
    printf("[成功] 已按%s对 %d 位游客排序（链表结点数据交换）。\n",
           by == 1 ? "第一日票价降序" : (by == 2 ? "年龄降序" : "姓名升序"), guestCount);
    for (p = guestHead; p != NULL && i < 10; p = p->next, i++)
        printf("  %2d. %-10s 入园 %d-%02d-%02d  %d岁  %.2fm  第一日 %.2f 元\n",
               i + 1, p->data.name, p->data.entry.year, p->data.entry.month, p->data.entry.day,
               p->data.age, p->data.height, p->data.p1);
    if (guestCount > 10) printf("  ... 其余 %d 位省略\n", guestCount - 10);
}

/* ---- 团体票数据管理 8：统计（人数、票型、票种、票价合计与极值） ---- */
void pageGuestStats(void) {
    GuestNode *p;
    int catCnt[4] = {0}, typeCnt[2] = {0}, i = 0;
    double sum1 = 0, sum2 = 0, maxp = 0, minp = 0;
    printf("\n========== 团体票数据统计 ==========\n");
    if (guestHead == NULL) { printf("[失败] 当前没有团体票游客记录。\n"); return; }
    for (p = guestHead; p != NULL; p = p->next) {
        double t = p->data.p1 + p->data.p2;
        i++;
        sum1 += p->data.p1;
        sum2 += p->data.p2;
        if (i == 1 || t > maxp) maxp = t;
        if (i == 1 || t < minp) minp = t;
        catCnt[p->data.cat]++;
        typeCnt[p->data.type == 2 ? 1 : 0]++;
    }
    printf("  游客总数：%d 位（单日票 %d 位 / 二天连票 %d 位）\n", guestCount, typeCnt[0], typeCnt[1]);
    printf("  第一日票价合计：%.2f 元 | 第二日票价合计：%.2f 元\n", sum1, sum2);
    printf("  两日票价合计（折前）：%.2f 元，人均 %.2f 元\n", sum1 + sum2, (sum1 + sum2) / guestCount);
    printf("  单人票价（折前）最高：%.2f 元，最低：%.2f 元\n", maxp, minp);
    printf("\n-- 按票种 --\n");
    for (i = 0; i < 4; i++) printf("  %s：%d 位\n", CAT_NAME[i], catCnt[i]);
    printf("[成功] 统计完成。\n");
}

/* ---- 团体票数据管理二级菜单（管理对象：GuestNode 团体游客记录链表） ---- */
void guestDataMenu(void) {
    int op;
    printf("\n----- 团体票数据管理（对象：GuestNode 团体游客记录链表）-----\n");
    printf("  1-批量录入  2-显示全部  3-按编号查询  4-插入游客\n");
    printf("  5-按编号删除 6-修改信息  7-按票价排序  8-统计   0-返回\n");
    for (;;) {
        op = inputInt("请选择(0~8): ", 0, 8);
        if (op == 0) break;
        switch (op) {
            case 1: pageGuestBuild();  break;
            case 2: pageGuestList();   break;
            case 3: pageGuestQuery();  break;
            case 4: pageGuestInsert(); break;
            case 5: pageGuestDelete(); break;
            case 6: pageGuestModify(); break;
            case 7: pageGuestSort();   break;
            case 8: pageGuestStats();  break;
        }
        pauseEnter();
    }
}

/* ---- 功能 15：文件管理（用户选择文件加载 / 保存） ---- */
void pageFileManager(void) {
    int op;
    char path[256];
    printf("\n========== 文件管理 ==========\n");
    printf("  1-选择日期规则文件加载   2-选择票价表文件加载\n");
    printf("  3-保存日期规则到文件     4-保存团体票游客名单到文件\n");
    printf("  5-读取团体票游客名单文件\n");
    op = inputInt("请选择(1~5): ", 1, 5);
    printf("请输入文件路径(直接回车使用默认): ");
    if (!readLine(path, sizeof(path))) return;
    if (op == 1) {
        if (path[0] == '\0') strcpy(path, DATA_FILE);
        dateListClear();
        loadData(path);
    } else if (op == 2) {
        if (path[0] == '\0') strcpy(path, PRICE_FILE);
        priceListClear();
        loadPrices(path);
    } else if (op == 3) {
        if (path[0] == '\0') strcpy(path, "tickets_saved.csv");
        saveData(path);
    } else if (op == 4) {
        if (path[0] == '\0') strcpy(path, "guests_saved.csv");
        if (guestHead == NULL) printf("[失败] 当前没有团体票游客记录，请先使用团体购票或团体票数据管理录入。\n");
        else saveGuests(path);
    } else {
        if (path[0] == '\0') strcpy(path, "guests_saved.csv");
        guestListClear();
        loadGuests(path);
    }
}

/* ---- 功能 8：程序自检（内置单元测试） ---- */
void pageSelfTest(void) {
    int pass = 0, fail = 0;
    Date a, b, today;
    PriceTable tab;
    int fb, tier, pred;
    char nm[64] = {0};

    printf("\n========== 程序自检（内置单元测试） ==========\n");

#define CHECK(cond, desc) do {                                  \
        if (cond) { printf("  [通过] %s\n", desc); pass++; }    \
        else      { printf("  [失败] %s\n", desc); fail++; }    \
    } while (0)

    printf("\n-- 1. 闰年与月份天数 --\n");
    CHECK(isLeap(2000) && isLeap(2024), "闰年判定：2000、2024 为闰年");
    CHECK(!isLeap(1900) && !isLeap(2100), "闰年判定：1900、2100 不是闰年");
    CHECK(daysInMonth(2024,2) == 29 && daysInMonth(2025,2) == 28, "2月天数：2024=29、2025=28");

    printf("\n-- 2. 公历序列号与日期互转 --\n");
    a.year = 1970; a.month = 1; a.day = 1;
    CHECK(daysFromCivil(a) == 0, "1970-01-01 的序列号为 0");
    b = civilFromDays(0);
    CHECK(b.year == 1970 && b.month == 1 && b.day == 1, "序列号 0 还原为 1970-01-01");
    a.year = 2026; a.month = 10; a.day = 28;
    b = civilFromDays(daysFromCivil(a));
    CHECK(b.year == 2026 && b.month == 10 && b.day == 28, "2026-10-28 往返转换一致");
    a.year = 2000; a.month = 2; a.day = 29;
    b = civilFromDays(daysFromCivil(a));
    CHECK(b.month == 2 && b.day == 29, "闰日 2000-02-29 往返转换一致");

    printf("\n-- 3. 星期计算（两种算法互相校验） --\n");
    a.year = 2026; a.month = 10; a.day = 28;
    CHECK(weekday(a) == 2 && weekdayFromSerial(a) == 2, "2026-10-28 是星期三");
    a.year = 2016; a.month = 7; a.day = 9;
    CHECK(weekday(a) == 5 && weekdayFromSerial(a) == 5, "2016-07-09 是星期六");
    a.year = 2000; a.month = 1; a.day = 1;
    CHECK(weekday(a) == 5 && weekdayFromSerial(a) == 5, "2000-01-01 是星期六");

    printf("\n-- 4. 日期加减与日期差 --\n");
    a.year = 2024; a.month = 2; a.day = 28; b = addDays(a, 1);
    CHECK(b.month == 2 && b.day == 29, "2024-02-28 +1 天 = 2024-02-29");
    a.year = 2023; a.month = 2; a.day = 28; b = addDays(a, 1);
    CHECK(b.month == 3 && b.day == 1, "2023-02-28 +1 天 = 2023-03-01");
    a.year = 2025; a.month = 12; a.day = 31; b = addDays(a, 1);
    CHECK(b.year == 2026 && b.month == 1 && b.day == 1, "2025-12-31 +1 天 = 2026-01-01");
    a.year = 2026; a.month = 1; a.day = 1; b.year = 2027; b.month = 1; b.day = 1;
    CHECK(dateDiff(a, b) == 365, "2026-01-01 到 2027-01-01 相差 365 天");

    printf("\n-- 5. 周岁计算 --\n");
    a.year = 1990; a.month = 5; a.day = 10; b.year = 2016; b.month = 7; b.day = 9;
    CHECK(calcAge(a, b) == 26, "1990-05-10 出生者 2016-07-09 时 26 周岁");
    a.year = 2000; a.month = 2; a.day = 29; b.year = 2024; b.month = 2; b.day = 28;
    CHECK(calcAge(a, b) == 23, "2 月 29 日生日，2 月 28 日仍未满周岁");
    a.year = 2000; a.month = 2; a.day = 29; b.year = 2024; b.month = 2; b.day = 29;
    CHECK(calcAge(a, b) == 24, "2 月 29 日生日，生日当天满 24 周岁");

    printf("\n-- 6. 票种判定 --\n");
    CHECK(category(1.75,30) == 1 && category(1.20,8) == 2 &&
          category(0.95,2) == 0 && category(1.65,70) == 3,
          "票种判定：常规/儿童/免票/老年 四类均正确");

    printf("\n-- 7. 票价计算（依赖 prices.csv） --\n");
    if (ptCount == 0) {
        printf("  [跳过] 未加载到 prices.csv，跳过票价用例\n");
    } else {
        a.year = 2016; a.month = 11; a.day = 9; tab = getPriceTable(a, &fb);
        CHECK(dayPrice(1, 0, tab) == 370.0, "2016 年成人平日票 = 370 元");
        CHECK(dayPrice(2, 0, tab) == 280.0, "2016 年儿童平日票 = 官方 280 元");
        CHECK(dayPrice(0, 0, tab) == 0.0,   "婴幼儿免票 = 0 元");
        a.year = 2016; a.month = 10; a.day = 1; tab = getPriceTable(a, &fb);
        CHECK(dayPrice(3, 3, tab) == 375.0, "2016 年老人特别高峰日票 = 官方 375 元");
        a.year = 2026; a.month = 10; a.day = 28; tab = getPriceTable(a, &fb);
        CHECK(dayPrice(2, 0, tab) == roundToCent(tab.price[0] * tab.discount / 100.0),
              "无官方优惠价的期次按折扣率估算");
    }

    printf("\n-- 8. 等级判定（依赖 tickets.csv） --\n");
    if (dbCount == 0) {
        printf("  [跳过] 未加载到 tickets.csv，跳过等级用例\n");
    } else {
        a.year = 2016; a.month = 7; a.day = 9;
        CHECK(getTier(a, nm, &pred) >= 2, "2016-07-09（周六、暑期）判定为高峰日");
        a.year = 2016; a.month = 2; a.day = 10;
        CHECK(getTier(a, nm, &pred) == 3, "2016-02-10（春节）判定为特别高峰日");
        a.year = 2026; a.month = 2; a.day = 14;
        CHECK(getTier(a, nm, &pred) == 0, "2026-02-14（周六但调休补班）按平日计");
    }

    printf("\n-- 9. 输入解析 --\n");
    CHECK(parseDateStr("2026-10-18", &a) && a.month == 10 && a.day == 18, "解析 2026-10-18");
    CHECK(parseDateStr("2026/10/18", &a) && parseDateStr("2026.10.18", &a) &&
          parseDateStr("20261018", &a) && a.day == 18, "解析 / . 与纯数字三种写法");
    CHECK(!parseDateStr("2026-13-40", &a), "拒绝非法日期 2026-13-40");
    CHECK(parseDateStr("today", &a) && dateCmp(a, getToday()) == 0, "解析关键字 today");

    printf("\n-- 10. 运行环境与显示宽度 --\n");
    today = getToday();
    printf("  系统当前日期：%d-%02d-%02d 星期%s\n",
           today.year, today.month, today.day, weekdayName(today));
    CHECK(validDate(today), "系统日期合法");
    CHECK(u8Width("常规日") == 6 && u8Width("abc") == 3, "UTF-8 宽度：中文 2 列、英文 1 列");

#undef CHECK
    printf("\n========================================\n");
    printf("自检结果：通过 %d 项，失败 %d 项\n", pass, fail);
    printf(fail == 0 ? "全部通过，核心算法正确。\n" : "存在失败项，请检查数据文件与算法。\n");
}

/* ============================ 主程序 ============================ */
void printMenu(void) {
    printf("\n================================================\n");
    printf("  上海迪士尼乐园票务计算系统  v4（单链表版）\n");
    printf("================================================\n");
    printf("  1. 单人购票计算        2. 多人团体购票\n");
    printf("  3. 票价日历            4. 最优入园日推荐\n");
    printf("  5. 特定日期一览        6. 历年票价表一览\n");
    printf("  7. 购票规则说明        8. 程序自检\n");
    printf("  9. 数据管理(增删改查排序统计) 10. 文件管理\n");
    printf("  0. 退出\n");
    printf("------------------------------------------------\n");
}

/* 日期规则数据管理二级菜单（管理对象：DateNode 日期规则链表 dateHead） */
void dateDataMenu(void) {
    int op;
    printf("\n----- 日期规则数据管理（对象：DateNode 日期规则链表 dateHead）-----\n");
    printf("  1-查询  2-增加  3-删除  4-修改  5-排序  6-统计  0-返回\n");
    for (;;) {
        op = inputInt("请选择(0~6): ", 0, 6);
        if (op == 0) break;
        switch (op) {
            case 1: pageQueryDates(); break;
            case 2: pageAddDate();    break;
            case 3: pageDeleteDate(); break;
            case 4: pageModifyDate(); break;
            case 5: pageSortDates();  break;
            case 6: pageStatistics(); break;
        }
        if (op != 0) pauseEnter();
    }
}

/* 数据管理入口：先选择管理对象（日期规则数据 / 团体票数据），再进入对应菜单 */
void dataMenu(void) {
    int obj;
    printf("\n----- 数据管理（请选择数据管理对象）-----\n");
    printf("  1-日期规则数据（dateHead 链表，tickets.csv）\n");
    printf("  2-团体票数据（guestHead 链表，团体游客记录）\n");
    printf("  0-返回\n");
    for (;;) {
        obj = inputInt("请选择管理对象(0~2): ", 0, 2);
        if (obj == 0) break;
        if (obj == 1) dateDataMenu();
        else          guestDataMenu();
    }
}

int main(void) {
    int choice, seq = 0;
    char path[256];

#ifdef _WIN32
    SetConsoleOutputCP(65001); SetConsoleCP(65001);
#endif

    printf("========== 系统初始化：请选择数据文件 ==========\n");
    printf("日期规则文件（直接回车使用默认 %s）: ", DATA_FILE);
    if (readLine(path, sizeof(path)) && path[0] != '\0') loadData(path);
    else loadData(DATA_FILE);
    printf("票价表文件（直接回车使用默认 %s）: ", PRICE_FILE);
    if (readLine(path, sizeof(path)) && path[0] != '\0') loadPrices(path);
    else loadPrices(PRICE_FILE);
    printLoadStats();

    for (;;) {
        printMenu();
        choice = inputInt("请选择功能(0~10): ", 0, 10);
        switch (choice) {
            case 1:  pageSingle(&seq);  break;
            case 2:  pageGroup(&seq);   break;
            case 3:  pageCalendar();    break;
            case 4:  pageBestDays();    break;
            case 5:  pageListDates();   break;
            case 6:  pagePriceTables(); break;
            case 7:  pageRules();       break;
            case 8:  pageSelfTest();    break;
            case 9:  dataMenu();        break;
            case 10: pageFileManager(); break;
            case 0:
                guestListClear(); dateListClear(); priceListClear();
                printf("\n感谢使用，再见！\n"); return 0;
            default: break;
        }
        pauseEnter();
    }
}
