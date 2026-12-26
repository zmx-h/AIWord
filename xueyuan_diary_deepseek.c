/*
 * 学院日记 - 第三学期（本地可运行版）
 * C11 / Windows / Code::Blocks
 *
 * 说明：
 * - 本版本是本地规则引擎，不调用网络 API。
 * - 所有关键数值、死亡判定、路线锁定和成绩结算均由 C 程序控制。
 * - 普通日常采用内置文本；后续可再接入 AI 扩写模块。
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>
#ifdef ENABLE_AI
#include <curl/curl.h>
#endif

#define C_RESET "\033[0m"
#define C_TITLE "\033[1;36m"
#define C_DIM "\033[90m"
#define C_GOOD "\033[1;32m"
#define C_WARN "\033[1;33m"

#define MAX_SCORE 130

typedef struct {
    int hp;
    int mood;
    int honesty;
    int openness;
    int affection_iris;
    int affection_jasmine;
    int affection_clover;
    int affection_feiyu;
    int affection_xuancao;
    int affection_xiuqiu;
    int affection_haiou;
    int affection_yulan; /* 隐藏好感，永不显示 */
    int second_semester_finished;
    int iris_cap;
    int clover_cap;
    int jasmine_help_count;
    int focus_character; /* 0=偏向茉莉的日常，1=偏向四叶草的日常；不向玩家显示 */
    int clover_route_open;
    int jasmine_route_open;
    int dead;
    int bird_rules_told;
    int rooftop_visits;
    int notebook_owned;
    int notebook_used;
    int little_prince;
    int reading_cards;
    int draftbooks;
    int study_points;
    int social_points;
    int semester_finished;
    int progress_stage; /* 存档恢复用的剧情节点 */
    int dream_told_count;
    int comfort_cooldown;
    int grade[6]; /* 化学、数学、语文、英语、物理、生物 */
    int grade_min[6];
    int grade_max[6];
    const char *subjects[6];
} Game;

enum { CHEM, MATH, CHINESE, ENGLISH, PHYSICS, BIOLOGY };

static int clamp_int(int x, int lo, int hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

static int rand_between(int lo, int hi) {
    return lo + rand() % (hi - lo + 1);
}

static Game *active_game = NULL;
static void show_status(const Game *g);
static void use_items(Game *g);
static int handle_hotkey(Game *g, const char *buf);
static void pause_line(void);
static void story_printf(const char *fmt, ...);
#ifdef ENABLE_AI
static int curl_ready = 0;
#endif

#ifdef ENABLE_AI
typedef struct { char *data; size_t size; } HttpBuffer;
static size_t curl_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    size_t n = size * nmemb;
    HttpBuffer *b = (HttpBuffer *)userdata;
    char *next = (char *)realloc(b->data, b->size + n + 1);
    if (!next) return 0;
    b->data = next; memcpy(b->data + b->size, ptr, n); b->size += n; b->data[b->size] = '\0';
    return n;
}
static char *json_escape(const char *src) {
    size_t cap = strlen(src) * 6 + 1, j = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    for (const unsigned char *p = (const unsigned char *)src; *p; ++p) {
        if (*p == '"' || *p == '\\') { out[j++]='\\'; out[j++]=(char)*p; }
        else if (*p == '\n') { out[j++]='\\'; out[j++]='n'; }
        else if (*p == '\r') { out[j++]='\\'; out[j++]='r'; }
        else if (*p == '\t') { out[j++]='\\'; out[j++]='t'; }
        else if (*p < 0x20) { /* omit control bytes */ }
        else out[j++]=(char)*p;
    }
    out[j]='\0'; return out;
}
static char *json_read_string(const char *p) {
    if (!p || *p != '"') return NULL;
    ++p; size_t cap = strlen(p) + 1, j = 0; char *out = (char *)malloc(cap);
    if (!out) return NULL;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            ++p;
            if (*p == 'n') out[j++]='\n'; else if (*p == 'r') out[j++]='\r';
            else if (*p == 't') out[j++]='\t'; else if (*p == '"' || *p == '\\' || *p == '/') out[j++]=*p;
            else if (*p == 'u' && p[1] && p[2] && p[3] && p[4]) { p += 4; }
            else out[j++]=*p;
        } else out[j++]=*p;
        ++p;
    }
    out[j]='\0'; return out;
}
static void ai_expand(const Game *g, const char *scene) {
    const char *key = getenv("DEEPSEEK_API_KEY");
    if (!key || !*key) return;
    const char *model = getenv("DEEPSEEK_MODEL");
    if (!model || !*model) model = "deepseek-flash";

    char context[4096];
    snprintf(context, sizeof(context),
      "你是文字冒险游戏《学院日记》的叙事协作AI。请接续当前场景，写出可以直接放进校园小说正文的叙事，不要解释创作过程。\n"
      "只描写环境、动作、心理活动和自然对话。不得创造新死亡规则；不得决定或改变任何数值、道具、成绩、路线锁定、人物关系结局；不得替玩家做选择；不得擅自让绝交角色和好；不得泄露隐藏好感或路线。重要事实以场景说明为准。\n"
      "文风自然、克制、准确，采用较为书面的校园小说叙述，避免网络口语、流水账、尴尬抒情和重复总结。人物对话保留符合年龄与性格的自然口吻。请写约150至260字，分成2至4个自然段；不加标题、选项、数值结算或规则说明。\n"
      "当前状态：HP=%d，心情=%d，诚信度=%d，开朗程度=%d；鸢尾好感=%d，茉莉好感=%d，四叶草好感=%d，飞羽好感=%d，绣球好感=%d。\n场景：%s",
      g->hp, g->mood, g->honesty, g->openness, g->affection_iris, g->affection_jasmine, g->affection_clover, g->affection_feiyu, g->affection_xiuqiu, scene);

    char *escaped = json_escape(context);
    if (!escaped) {
        story_printf("\n（AI叙事失败：无法整理请求内容。）\n");
        return;
    }
    size_t bodycap = strlen(escaped) + strlen(model) + 192;
    char *body = (char *)malloc(bodycap);
    if (!body) {
        free(escaped);
        story_printf("\n（AI叙事失败：内存不足。）\n");
        return;
    }
    snprintf(body, bodycap,
        "{\"model\":\"%s\",\"reasoning\":{\"effort\":\"none\"},\"max_output_tokens\":900,\"input\":\"%s\"}",
        model, escaped);
    free(escaped);

    if (!curl_ready) {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            free(body);
            story_printf("\n（AI叙事失败：网络组件初始化失败。）\n");
            return;
        }
        curl_ready = 1;
    }
    CURL *curl = curl_easy_init();
    if (!curl) {
        free(body);
        story_printf("\n（AI叙事失败：无法创建网络请求。）\n");
        return;
    }

    HttpBuffer response = {0};
    struct curl_slist *headers = NULL;
    char auth[2048];
    char curl_error[CURL_ERROR_SIZE] = {0};
    snprintf(auth, sizeof(auth), "Authorization: Bearer %s", key);
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, auth);
    curl_easy_setopt(curl, CURLOPT_URL, "https://api.deepseek.com/responses");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, curl_error);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 35L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    CURLcode code = curl_easy_perform(curl);
    long http_status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_status);

    if (code != CURLE_OK) {
        char message[512];
        snprintf(message, sizeof(message), "（AI叙事请求失败：%s。请检查网络后重试。）",
                 curl_error[0] ? curl_error : curl_easy_strerror(code));
        story_printf("\n%s\n", message);
    } else if (http_status < 200 || http_status >= 300) {
        char message[256];
        snprintf(message, sizeof(message), "（AI叙事请求失败：DeepSeek 返回 HTTP %ld。请检查密钥、账户余额或请求限制。）", http_status);
        story_printf("\n%s\n", message);
    } else if (!response.data) {
        story_printf("\n（AI叙事失败：接口返回了空响应。）\n");
    } else {
        char *tag = strstr(response.data, "\"type\":\"output_text\"");
        if (!tag) tag = strstr(response.data, "\"type\": \"output_text\"");
        char *textkey = tag ? strstr(tag, "\"text\"") : NULL;
        char *colon = textkey ? strchr(textkey, ':') : NULL;
        char *value_start = colon ? colon + 1 : NULL;
        if (value_start) {
            while (*value_start == ' ' || *value_start == '\t' || *value_start == '\r' || *value_start == '\n') ++value_start;
        }
        char *answer = value_start ? json_read_string(value_start) : NULL;
        if (answer && *answer) {
            story_printf("\n【AI续写】\n%s\n", answer);
        } else {
            story_printf("\n（AI请求已成功，但没有解析到正文。请检查接口响应格式。）\n");
        }
        free(answer);
    }

    free(response.data);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    free(body);
}

#else
static void ai_expand(const Game *g, const char *scene) { (void)g; (void)scene; }
#endif

static int save_game(const Game *g) {
    FILE *fp = fopen("xueyuan_diary.sav", "wb");
    if (!fp) return 0;
    Game copy = *g;
    /* 文件不保存进程内字符串指针，读取后会重新绑定科目名称。 */
    for (int i = 0; i < 6; ++i) copy.subjects[i] = NULL;
    int ok = fwrite(&copy, sizeof(copy), 1, fp) == 1;
    fclose(fp);
    return ok;
}

static int load_game(Game *g) {
    FILE *fp = fopen("xueyuan_diary.sav", "rb");
    if (!fp) return 0;
    Game copy;
    int ok = fread(&copy, sizeof(copy), 1, fp) == 1;
    fclose(fp);
    if (!ok) return 0;
    *g = copy;
    g->subjects[CHEM] = "化学"; g->subjects[MATH] = "数学";
    g->subjects[CHINESE] = "语文"; g->subjects[ENGLISH] = "英语";
    g->subjects[PHYSICS] = "物理"; g->subjects[BIOLOGY] = "生物";
    return 1;
}

static void pause_line(void) {
    char buf[64];
    for (;;) {
        /* 网页桥接器识别此标记，并显示“继续”按钮；终端游玩时标记不影响剧情。 */
        printf("\n@@WEB_PAUSE@@\n");
        fflush(stdout);
        if (!fgets(buf, sizeof(buf), stdin)) return;
        if (buf[0] == '\n' || buf[0] == '\r') return;
        if (active_game && handle_hotkey(active_game, buf)) continue;
        printf("请继续。\n");
        fflush(stdout);
    }
}


/* 剧情文本逐行推进；菜单、状态栏和背包界面保持连续显示。 */
/* 连续剧情按“小段”推进：遇到空行或累计 4 行正文才暂停一次，
 * 不再每打印一行就等待回车，读起来更连贯。 */
#define STORY_LINES_PER_PAUSE 4

static void story_printf(const char *fmt, ...) {
    char buffer[16384];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    static int pending_lines = 0;
    int has_text = 0;
    for (const char *p = buffer; *p; ++p) {
        putchar((unsigned char)*p);
        if (*p == '\n') {
            if (has_text) {
                pending_lines++;
                if (pending_lines >= STORY_LINES_PER_PAUSE) {
                    pause_line();
                    pending_lines = 0;
                }
            }
            has_text = 0;
        } else if (*p != ' ' && *p != '\t' && *p != '\r') {
            has_text = 1;
        }
    }
    fflush(stdout);
}

static int handle_hotkey(Game *g, const char *buf) {
    if (!buf || !buf[0]) return 0;
    if (buf[0] == 's' || buf[0] == 'S') {
        printf(save_game(g) ? "已保存到 xueyuan_diary.sav。\n" : "存档失败，请检查目录权限。\n");
        return 1;
    }
    if (buf[0] == 'l' || buf[0] == 'L') {
        if (load_game(g)) printf("读档成功。当前状态已恢复；请从当前场景继续。\n");
        else printf("没有找到有效存档。\n");
        return 1;
    }
    if (buf[0] == 'b' || buf[0] == 'B') {
        use_items(g);
        show_status(g);
        return 1;
    }
    return 0;
}

static int choose(const char *prompt, const char *a, const char *b, const char *c) {
    char buf[64];
    int max = c ? 3 : (b ? 2 : 1);
    for (;;) {
        if (active_game) show_status(active_game);
        printf("\n%s\n", prompt);
        if (a) printf("1. %s\n", a);
        if (b) printf("2. %s\n", b);
        if (c) printf("3. %s\n", c);
        printf("> ");
        fflush(stdout); /* 网页前端通过管道读取时，必须主动刷新选择提示 */
        if (!fgets(buf, sizeof(buf), stdin)) return 1;
        if (active_game && handle_hotkey(active_game, buf)) continue;
        int n = atoi(buf);
        if (n >= 1 && n <= max) return n;
        printf("请输入有效选项。\n");
    }
}

static int choose4(const char *prompt, const char *a, const char *b,
                   const char *c, const char *d) {
    char buf[64];
    for (;;) {
        if (active_game) show_status(active_game);
        printf("\n%s\n1. %s\n2. %s\n3. %s\n4. %s\n> ", prompt, a, b, c, d);
        fflush(stdout);
        if (!fgets(buf, sizeof(buf), stdin)) return 1;
        if (active_game && handle_hotkey(active_game, buf)) continue;
        int n = atoi(buf);
        if (n >= 1 && n <= 4) return n;
        printf("请输入1到4之间的选项。\n");
    }
}

static int choose5(const char *prompt, const char *a, const char *b,
                   const char *c, const char *d, const char *e) {
    char buf[64];
    for (;;) {
        if (active_game) show_status(active_game);
        printf("\n%s\n1. %s\n2. %s\n3. %s\n4. %s\n5. %s\n> ", prompt, a, b, c, d, e);
        fflush(stdout); /* 确保网页能及时收到选项 */
        if (!fgets(buf, sizeof(buf), stdin)) return 1;
        if (active_game && handle_hotkey(active_game, buf)) continue;
        int n = atoi(buf);
        if (n >= 1 && n <= 5) return n;
        printf("请输入1到5之间的选项。\n");
    }
}

static void line(void) {
    printf("\n%s━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━%s\n", C_DIM, C_RESET);
}

static void show_status(const Game *g) {
    line();
    printf("%s【状态】%s\n", C_TITLE, C_RESET);
    printf("HP：%s%d/100%s    心情：%s%d/100%s    诚信度：%s%d/100%s\n",
           g->hp <= 25 ? C_WARN : C_GOOD, g->hp, C_RESET,
           g->mood <= 25 ? C_WARN : C_GOOD, g->mood, C_RESET,
           g->honesty <= 25 ? C_WARN : C_GOOD, g->honesty, C_RESET);
    printf("开朗程度：%d/100    学习投入：%d    社交经历：%d\n",
           g->openness, g->study_points, g->social_points);
    printf("%s【人物关系】%s\n", C_TITLE, C_RESET);
    printf("鸢尾：");
    if (g->affection_iris >= 50) printf("%d/100\n", g->affection_iris);
    else printf("???\n");
    printf("茉莉：");
    if (g->affection_jasmine >= 50) printf("%d/100\n", g->affection_jasmine);
    else printf("???\n");
    printf("四叶草：");
    if (g->affection_clover >= 50) printf("%d/100\n", g->affection_clover);
    else printf("???\n");
    printf("飞羽：");
    if (g->affection_feiyu >= 50) printf("%d/100\n", g->affection_feiyu);
    else printf("???\n");
    printf("绣球：");
    if (g->affection_xiuqiu >= 50) printf("%d/100\n", g->affection_xiuqiu);
    else printf("???\n");
    /* 网页端专用状态快照；前端直接读取结构化数据，不再猜测剧情文本。 */
    printf("@@STATUS@@{\"hp\":%d,\"mood\":%d,\"honesty\":%d,\"openness\":%d,\"iris\":%d,\"jasmine\":%d,\"clover\":%d,\"feiyu\":%d,\"xiuqiu\":%d,\"study\":%d,\"social\":%d,\"prince\":%d,\"cards\":%d,\"drafts\":%d,\"notebook\":%d}\n",
           g->hp, g->mood, g->honesty, g->openness,
           g->affection_iris, g->affection_jasmine, g->affection_clover,
           g->affection_feiyu, g->affection_xiuqiu,
           g->study_points, g->social_points, g->little_prince,
           g->reading_cards, g->draftbooks, g->notebook_owned);
    line();
}

static void apply_mood(Game *g, int delta) {
    g->mood = clamp_int(g->mood + delta, 0, 100);
    if (g->mood == 0) {
        story_printf("\n你感到无法再支撑下去。视线逐渐模糊……\n");
        g->dead = 1;
    }
}

static void apply_hp(Game *g, int delta) {
    g->hp = clamp_int(g->hp + delta, 0, 100);
    if (g->hp == 0) {
        story_printf("\n你突感不适，晕倒在地，不幸身亡。\n");
        g->dead = 1;
    }
}

static void add_openness(Game *g, int delta) {
    g->openness = clamp_int(g->openness + delta, 0, 100);
}

static void add_affection(int *value, int cap, int delta) {
    *value = clamp_int(*value + delta, 0, cap);
}

static void init_game(Game *g) {
    memset(g, 0, sizeof(*g));
    g->hp = 100;
    g->mood = 50;
    g->honesty = 80;
    g->openness = 20;

    g->affection_iris = 80;
    g->affection_jasmine = 70;
    g->affection_clover = 70;
    g->affection_feiyu = 50;
    g->affection_xuancao = 50;
    g->affection_xiuqiu = 22;
    g->affection_haiou = 50;
    g->affection_yulan = 60; /* 隐藏，不显示 */

    g->iris_cap = 100;
    g->clover_cap = 100;
    g->jasmine_route_open = 1;
    g->clover_route_open = 1;

    g->grade_min[CHEM] = 10;    g->grade_max[CHEM] = 50;
    g->grade_min[MATH] = 75;    g->grade_max[MATH] = 130;
    g->grade_min[CHINESE] = 70; g->grade_max[CHINESE] = 110;
    g->grade_min[ENGLISH] = 70; g->grade_max[ENGLISH] = 110;
    g->grade_min[PHYSICS] = 30; g->grade_max[PHYSICS] = 90;
    g->grade_min[BIOLOGY] = 40; g->grade_max[BIOLOGY] = 80;

    g->subjects[CHEM] = "化学";
    g->subjects[MATH] = "数学";
    g->subjects[CHINESE] = "语文";
    g->subjects[ENGLISH] = "英语";
    g->subjects[PHYSICS] = "物理";
    g->subjects[BIOLOGY] = "生物";

    /* 初始成绩为可调整的示例值，均处于永久成绩边界内。 */
    g->grade[CHEM] = 35;
    g->grade[MATH] = 105;
    g->grade[CHINESE] = 92;
    g->grade[ENGLISH] = 94;
    g->grade[PHYSICS] = 68;
    g->grade[BIOLOGY] = 62;
    g->little_prince = 1;
}


/* ---------------- 第二学期 ---------------- */

static void second_semester_opening(Game *g) {
    line();
    story_printf("《学院日记》\n第二学期\n\n");
    story_printf("熬过了一整个学期的校园适应期，你在班级里依然没能交到任何知心朋友。\n");
    story_printf("不过你的成绩已经稳稳排在班级前15名，所以还是有不少女同学主动过来和你拉近关系。\n");
    story_printf("而今天，高一第二学期的开学日。\n");
    story_printf("你忐忑地走进班级，碰面见到了第一个曾经的同班同学——鸢尾。\n");
    story_printf("高一入学时，你原本申请了住校。但在不到一周时间里，你就因为实在难以忍受住校生活，\n");
    story_printf("匆匆办理了走读，只有中午回到宿舍休息。鸢尾，曾是你之前的舍友，这学期开始办理了退宿。\n");
    story_printf("同时她也是你进入高中至今第一个，较为亲近的同学。\n");
    story_printf("“嗨！我们又分到一个班级了呢，我们一起去新班级吧！”\n");
    story_printf("你回过神点点头，跟她一起来到新班级。她告诉你，你们班选择去大理的同学依旧在同一个班级里。\n");
    g->affection_iris = 80;

    story_printf("\n你和鸢尾、萱草坐在同一排。萱草和鸢尾是好朋友，分别负责班级里的数学和语文事务。\n");
    story_printf("课间，你听她们聊起新学期的安排。你偶尔插上几句话，大多数时候只是听着。\n");
    ai_expand(g, "第二学期刚开学，你和鸢尾、萱草坐在同一排。鸢尾比较主动，萱草做事利落。描写三人课间普通交流。");
    story_printf("后来一次闲聊中，鸢尾把一本英文版《小王子》递给你。\n");
    story_printf("“这本书你可以看看。”\n");
    g->little_prince = 1;
    story_printf("获得道具：英文版《小王子》。\n");
    add_openness(g, 1);
}

static void lunch_event(Game *g) {
    story_printf("\n中午放学铃响了。教室里的人陆续收拾东西，走廊很快热闹起来。\n");
    int r = choose("你准备怎么离开教室？", "等所有人离开后再出去", "趁人群还没散开，直接冲出教室", NULL);
    if (r == 1) {
        apply_hp(g, -80);
        story_printf("\n你等到教室几乎空了才起身。拥挤的走廊让你感到不适，身体也有些吃不消。\n");
    } else {
        apply_mood(g, 20);
        add_openness(g, 1);
        story_printf("\n你跟着人群快步走出教室，终于赶在走廊最拥挤之前离开。\n心情+20。\n");
    }
    if (g->dead) return;
    story_printf("\n餐厅阿姨看见你，像往常一样笑着和你打招呼，还顺口问了问今天的饭菜合不合胃口。\n");
    story_printf("你简短地作了回应，心情稍微放松了一些。\n");
    apply_mood(g, 2);
    ai_expand(g, "午饭时，你遇见餐厅阿姨。阿姨像往常一样和她说笑，问起饭菜合不合胃口。扩写这段简短、熟悉的日常，让场景自然结束并过渡到接下来的校园活动。不要添加新人物或新事件。");
}

static void yulan_market(Game *g) {
    story_printf("\n跳蚤市场那天，班主任临时调整了座位。你后面坐着玉兰，前面是四叶草。\n");
    story_printf("你一直很在意四叶草，只是两人平时并没有太多交集。她和茉莉关系很好。\n");
    story_printf("整理摊位时，你发现自己和玉兰恰好落在队伍后面。\n");
    story_printf("玉兰有些拘谨地问：“要不要一起去逛逛？”\n");
    int r = choose("你怎么回答？", "答应她", "拒绝", NULL);
    if (r == 1) {
        g->affection_yulan = clamp_int(g->affection_yulan + 10, 0, 150);
        story_printf("\n你点头答应。玉兰像是松了口气，与你并肩走进热闹的人群。\n");
    } else {
        story_printf("\n你刚想开口拒绝，身体便突然感到不适。\n");
        apply_hp(g, -100);
    }
    if (!g->dead) ai_expand(g, "跳蚤市场上，你接受了玉兰一起逛逛的邀请。玉兰性格拘谨，天生自来卷、戴眼镜；两人互相主动靠近，但不要替玉兰编写重大身世或攻略剧情。描写逛市场时自然、克制的交流。");
}

static void dorm_return_event(Game *g) {
    if (g->dead) return;
    story_printf("\n开学典礼结束后，你回宿舍收拾床铺和生活用品。\n");
    story_printf("新宿舍里有萱草、玉兰、绣球、海鸥和飞羽。除了玉兰，其他人都是原班同学。\n");
    story_printf("萱草做事干脆，常把宿舍事务安排得井井有条；玉兰天生自来卷，戴着眼镜，说话轻声，和陌生人相处时格外拘谨。\n");
    story_printf("绣球看起来随和，习惯主动找人同行；海鸥比她安静些，熟悉之后才会慢慢打开话匣子。飞羽和茉莉关系很好，待人友善，不过你们还不算熟。\n");
    int r = choose5("你想和谁一起回宿舍？",
                    "萱草", "玉兰", "绣球", "海鸥和飞羽", "等一会儿，独自一人");
    if (r == 1) {
        apply_hp(g, -10);
        story_printf("\n你和萱草一起回去。她一路上说了些班级里的事情。\n");
    } else if (r == 2) {
        g->affection_yulan = clamp_int(g->affection_yulan + 5, 0, 150);
        apply_hp(g, -30);
        story_printf("\n你和玉兰一起回宿舍。路上她的话不多，但偶尔会主动问你一些事情。\n");
    } else if (r == 3) {
        apply_hp(g, -20);
        story_printf("\n你和绣球一起回去。她似乎很自然地将你视作同行的伙伴。\n");
    } else if (r == 4) {
        apply_hp(g, -40);
        story_printf("\n你和海鸥、飞羽一起回去。她们一路上聊着班里的新鲜事。\n");
    } else {
        story_printf("\n你在原地等了一会儿。走廊的人声渐渐远去，你最后决定独自回去。\n");
        apply_hp(g, 50);
        apply_mood(g, 10);
        story_printf("HP+50，心情+10。\n");
    }
    if (!g->dead) ai_expand(g, "开学典礼后，你选择了和一位舍友一起回宿舍，或独自回去。按照前文实际选择续写这段路上的普通交流与宿舍氛围，不改变任何属性和人物关系。");
}

static void xiuqiu_partner(Game *g) {
    story_printf("\n过了几天，绣球在宿舍里主动找你说话。\n");
    story_printf("她说自己最近总是一个人行动，问你要不要一起吃饭、一起去教室。\n");
    int r = choose("你怎么回答？", "答应和她一起", "婉拒", NULL);
    if (r == 1) {
        g->affection_xiuqiu = clamp_int(g->affection_xiuqiu + 30, 0, 150);
        add_openness(g, 1);
        story_printf("\n绣球明显高兴起来。此后的一段时间里，你们常常结伴去食堂或教室。\n好感+30。\n");
    } else {
        story_printf("\n你刚想婉拒，身体便突然感到不适。\n");
        apply_hp(g, -100);
    }
    if (!g->dead) ai_expand(g, "绣球邀请你一起吃饭、一起去教室，你已经答应。绣球因此很高兴，两人暂时成为搭子。描写之后一次普通同行，不要把她的暗恋对象提前写成重要角色。");
}

static void xiuqiu_partner_followup(Game *g) {
    if (g->dead) return;
    story_printf("\n一段时间过去，你和绣球仍然经常一起行动。\n");
    story_printf("起初，你们会聊学校、宿舍和最近发生的小事。\n");
    story_printf("但渐渐地，绣球的话题越来越集中在她暗恋的那个人身上。\n");
    story_printf("那是一个对她颇为友善的陌生人。起初你还会认真听她讲述，后来却渐渐不知道该如何回应。\n");
    int q = choose("你准备怎么做？", "结束搭子关系", "继续忍受", NULL);
    if (q == 1) {
        apply_hp(g, 50);
        story_printf("\n你委婉地结束了搭子关系，终于能把时间留给自己。\nHP+50。\n");
    } else {
        story_printf("\n你继续勉强自己听下去。渐渐地，疲惫感变得难以承受。\n");
        apply_hp(g, -100);
    }
    if (!g->dead) ai_expand(g, "你与绣球相处一段时间后，发现对方越来越常谈论暗恋对象。根据你刚才选择结束搭子关系或继续相处的实际结果，描写之后的情绪和日常变化；不要改变该选择的结果。");
}

static void sports_class(Game *g) {
    if (g->dead) return;
    story_printf("\n体育课上，你和茉莉、四叶草分到同一组活动。\n");
    story_printf("休息时，茉莉聊起作业，四叶草也顺势问了你几道题。\n");
    int r = choose("你要和她们闲聊一会儿吗？", "一起聊天", "先休息，不多说话", NULL);
    if (r == 1) {
        g->affection_clover = clamp_int(g->affection_clover + 5, 0, 150);
        g->affection_jasmine = clamp_int(g->affection_jasmine + 5, 0, 150);
        g->honesty = clamp_int(g->honesty + 5, 0, 100);
        add_openness(g, 2);
        story_printf("\n这段交谈进行得颇为愉快。因为你写作业很快，她们开玩笑地叫你“作业收割机”。\n");
        story_printf("四叶草好感+5，茉莉好感+5，诚信度+5。\n");
    } else {
        apply_hp(g, 10);
        story_printf("\n你没有加入她们的话题，只在一旁安静地休息。\n");
    }
    ai_expand(g, "体育课后，你和茉莉、四叶草有一段短暂相处。根据她刚才选择闲聊或休息的结果，补写自然的同学互动。四叶草和茉莉仍是好友，不添加关系冲突。");
}

static void second_semester_free_days(Game *g) {
    story_printf("\n接下来的一段时间，校园生活逐渐有了规律。你可以自己安排课余时间。\n");
    for (int day = 1; day <= 6 && !g->dead; day++) {
        story_printf("\n%s【第二学期 · 日常 %d】%s\n", C_TITLE, day, C_RESET);
        if (day == 1) ai_expand(g, "第二学期普通校园日常。你性格内敛，正在适应班级生活。不要引入重大冲突或新规则。");
        int r = choose("放学后，你想做什么？", "去图书馆阅读", "留下来复习或做题", "和同学聊一会儿");
        if (r == 1) {
            story_printf("\n图书馆里很安静。你在靠窗的位置坐下。\n");
            apply_mood(g, 3);
            g->study_points++;
            if (rand_between(1, 100) <= 30) {
                g->reading_cards++;
                story_printf("你参加了图书馆的阅读活动，获得一张阅读卡。\n");
            }
        } else if (r == 2) {
            story_printf("\n你重新检查了当天的作业，又做了几道额外练习。\n");
            g->study_points += 2;
            if (rand_between(1, 100) <= 25) {
                g->draftbooks++;
                story_printf("你整理数学题时，得到一本空白草稿本。\n");
            }
        } else {
            story_printf("\n你与同学谈起一些日常的校园话题。虽然大多时候还是听对方说，\n");
            story_printf("但你也比从前更能自然地参与交谈。\n");
            add_openness(g, 2);
            g->social_points++;
            if (rand_between(1, 100) <= 35) {
                g->affection_iris = clamp_int(g->affection_iris + 1, 0, g->iris_cap);
            }
        }
        if (day == 2) {
            story_printf("\n傍晚，你远远看见天台门边有只小鸟停留了一会儿。\n");
            story_printf("你没有走近，只将那一幕留在了记忆里。\n");
        }
        if (rand_between(1, 100) <= 25) {
            story_printf("\n夜间，你的睡眠依旧不够安稳。第二天精神稍差，但很快调整了过来。\n");
            apply_mood(g, -2);
        }

    }
}

static void second_semester_end(Game *g) {
    if (g->dead) return;
    line();
    story_printf("\n                    第二学期 · 最后一周\n");
    line();
    story_printf("学期接近尾声，黑板上的倒计时被擦掉，课桌里也堆满了试卷和复习资料。\n");
    story_printf("最后一场考试结束后，教室里响起一阵轻松的交谈声。有人讨论假期计划，有人忙着交换联系方式。\n");
    story_printf("你也完成了这一阶段的考试。平时积累的学习投入让成绩保持在比较稳定的范围。\n");
    story_printf("\n【学期收尾】\n");
    story_printf("你把课本、试卷和文具分门别类装进书包，擦干净桌面，确认没有东西落下。\n");
    story_printf("放学铃响起。走廊里的人渐渐散去，教室也一点点安静下来。\n");
    story_printf("走出校门时，你意识到：从今天起，暂时不用再按学校的作息起床了。\n");
    story_printf("\n第二学期正式结束。接下来是暑假。\n");
    g->second_semester_finished = 1;
}

static void summer_break(Game *g) {
    if (g->dead) return;
    line();
    story_printf("\n                         暑 假\n");
    story_printf("                  第二学期结束 · 假期开始\n");
    line();
    story_printf("离校那天，天气已经有了些暑意。回到家后，你把校服收进衣柜，又将书包里的试卷和课本逐一整理出来。\n");
    story_printf("日程表上不再有早读和课程安排，早晨也不必再匆忙赶去学校。\n");
    story_printf("手机始终很安静。假期里，没有同学主动联系你；你也没有特意打扰谁。\n");
    story_printf("最初几天，你还不太习惯这样空闲的生活。等到真正放松下来，才发现时间似乎也慢了许多。\n");

    g->affection_iris = clamp_int(g->affection_iris - 15, 0, 150);
    g->affection_jasmine = clamp_int(g->affection_jasmine - 15, 0, 150);
    g->affection_clover = clamp_int(g->affection_clover - 15, 0, 150);
    g->affection_feiyu = clamp_int(g->affection_feiyu - 15, 0, 150);
    g->affection_xuancao = clamp_int(g->affection_xuancao - 15, 0, 150);
    g->affection_xiuqiu = clamp_int(g->affection_xiuqiu - 15, 0, 150);
    g->affection_haiou = clamp_int(g->affection_haiou - 15, 0, 150);
    g->affection_yulan = clamp_int(g->affection_yulan - 15, 0, 150);
    ai_expand(g, "第二学期结束后的暑假开端。你独自在家，假期没有任何同学联系她。描写从校园生活切换到假期生活的安静感，不要出现同学来信、电话或消息，不要引入新事件。");

    for (int day = 1; day <= 5 && !g->dead; day++) {
        int family_available = (rand_between(1, 3) == 1);
        int r;
        const char *activity = "";
        story_printf("\n【暑假生活 · 第%d天】\n", day);
        if (day == 1) {
            story_printf("假期的第一天，你醒得比平时晚了一些。早餐后，你在房间里待了一会儿，才开始考虑今天要做什么。\n");
        } else {
            story_printf("又过了一天。窗外的光线和前几日没有太大区别，日子仍按自己的节奏向前。\n");
        }

        if (family_available) {
            r = choose4("今天想把时间花在哪里？", "玩游戏", "看番", "学习", "和家人出去玩");
        } else {
            r = choose("今天想把时间花在哪里？", "玩游戏", "看番", "学习");
        }

        if (r == 1) {
            activity = "玩游戏";
            story_printf("\n你打开游戏，原本只打算玩一会儿，回过神时才发现已经过去了不少时间。暂时不用考虑学校里的事情，心情也轻松了些。\n");
            apply_mood(g, 3);
        } else if (r == 2) {
            activity = "看番";
            story_printf("\n你挑了一部之前就想看的动画。几集连着看下来，故事里的情节让你暂时忘记了时间。\n");
            apply_mood(g, 3);
        } else if (r == 3) {
            activity = "学习";
            story_printf("\n你把课本和练习册拿到桌上，按照自己的节奏完成了一部分学习任务。没有课堂进度催促，反而能把不熟悉的内容重新看一遍。\n");
            g->study_points++;
        } else if (r == 4 && family_available) {
            activity = "和家人出去玩";
            story_printf("\n家人提议出门走走。你们一起吃了午饭，又在附近逛了一阵。一路上没有学校里的琐事，难得的闲暇让你放松了不少。\n");
            apply_mood(g, 8);
        }

        char ai_scene[640];
        snprintf(ai_scene, sizeof(ai_scene),
            "暑假第%d天，你选择了‘%s’。假期期间没有任何同学联系你；只围绕这个活动扩写当日的环境、细节和你的感受，并自然收束到傍晚或夜晚，为下一天留下过渡。不要添加第五种活动，不要改变数值，不要让同学联系你。",
            day, activity);
        ai_expand(g, ai_scene);
    }

    line();
    story_printf("\n                         暑 假 结 束\n");
    line();
    story_printf("假期的最后几天，你开始整理书包，检查新学期要用的课本和文具。桌上的暑假作业已经完成了一部分，剩下的也被你按科目收好。\n");
    story_printf("闹钟重新设回上学时的时间。夜里，你看了一眼窗外，意识到这段安静的假期即将结束。\n");
    story_printf("明天，你就要回到学校了。\n");
}

static void intro(Game *g) {
    line();
    story_printf("《学院日记》\n第三学期 · 开学日\n\n");
    story_printf("新学期开始了。你重新走进熟悉的教学楼，发现班级已经换了班主任。\n");
    story_printf("大家似乎都很开心。有人主动和你聊天时，你会认真接话，\n");
    story_printf("但仍然不太擅长主动开启新的话题。\n\n");
    story_printf("你和鸢尾成为同桌。你的座位在茉莉和飞羽前面，她们是同桌；四叶草与萱草坐在一起。\n");
    story_printf("\n你开始重新留意身边的人。\n");
    story_printf("鸢尾：曾经的舍友，也是你在高中最早亲近起来的同学。她做事利落，待人自然，\n");
    story_printf("有时会凭自己的判断觉得某些事不算秘密，却并非不在意你的感受。\n");
    story_printf("萱草：性格相对爽快，熟悉班级事务，和鸢尾曾经关系很好。\n");
    story_printf("茉莉：不太擅长把心里的话完整说出来，遇到误会时常常显得笨拙而沉默。\n");
    story_printf("飞羽：和茉莉关系亲近，平时愿意替朋友出头，但有时会因为看到的片面情况而误解别人。\n");
    story_printf("四叶草：数学课代表，做事认真，和茉莉曾经非常亲密。她不太会主动解释自己的委屈。\n");
    story_printf("玉兰：有些社恐，天生自来卷，戴着眼镜。她不常主动融入人群，但会认真回应主动靠近的人。\n");
    story_printf("绣球：曾经和海鸥关系很好，如今更习惯找人结伴。她有时会把话题反复放在自己的心事上。\n");
    story_printf("海鸥：和绣球曾是好友，后来两人逐渐疏远。她更倾向于保持自己的交友节奏。\n");
    story_printf("你逐渐察觉鸢尾和萱草之间有些隔阂，却没有继续深究。\n");
    story_printf("她们似乎不再像以前那样互相等待，萱草也很少主动去找鸢尾。\n");
    story_printf("你希望自己能慢慢学会与人相处，也不想因此落下学业。\n");
    ai_expand(g, "第三学期刚开学。你发现鸢尾和萱草之间有些疏远，但这与MP3事件无关；没有新的矛盾爆发。你成为茉莉和飞羽的前桌，四叶草与萱草同桌。描写开学后教室里自然的相处氛围，不擅自改变任何关系。");
    line();

    story_printf("前段时间，茉莉和四叶草之间发生了一些不愉快。她们都显得疲惫，\n");
    story_printf("飞羽也因为误会而卷入其中。你想了很久，决定先去陪陪其中一人。\n");
    int r = choose("你先去找谁？", "茉莉", "四叶草", NULL);
    if (r == 1) {
        g->affection_jasmine = clamp_int(g->affection_jasmine + 10, 0, 150);
        g->affection_clover = clamp_int(g->affection_clover - 50, 0, 150);
        apply_hp(g, -50);
        g->jasmine_route_open = 1;
        g->clover_route_open = 0;
        g->focus_character = 0;
        story_printf("\n你走到茉莉身边。她的眼睛还有些红，飞羽也安静地陪在她旁边。\n");
        story_printf("你留下来陪她说了一会儿话。茉莉好感+10。\n");
    } else {
        g->affection_clover = clamp_int(g->affection_clover + 20, 0, 150);
        g->jasmine_route_open = 1;
        g->clover_route_open = 1;
        g->focus_character = 1;
        story_printf("\n你走到四叶草身边。她看起来很疲惫，却还是努力维持着平静。\n");
        story_printf("你陪她坐了一会儿。四叶草好感+20。\n");
    }
}

static void rooftop(Game *g) {
    g->rooftop_visits++;
    story_printf("\n你来到学校天台。风从栏杆边吹过，远处传来操场上的声音。\n");
    if (!g->notebook_owned && rand_between(1, 100) <= 18) {
        g->notebook_owned = 1;
        story_printf("你在天台角落发现一本保存完好的《学姐笔记》。\n");
        story_printf("获得道具：《学姐笔记》。\n");
    } else if (rand_between(1, 100) <= 55) {
        story_printf("今天是晚饭时间。一只小鸟落在不远处。\n");
        story_printf("它似乎知道一些你经历过的事情。\n");
        if (g->bird_rules_told < 2) {
            int rule = g->bird_rules_told + 1;
            if (rule == 1)
                story_printf("小鸟告诉你：不要在背后说任何人的坏话。\n");
            else
                story_printf("小鸟告诉你：如果有人邀请你，而你心里已经知道不能拒绝，就不要拒绝那份邀请。\n");
            g->bird_rules_told++;
        } else {
            story_printf("小鸟没有再讲新的规则，只是轻轻唱起歌。\n");
            apply_mood(g, -15);
        }
    } else {
        story_printf("天台很安静。你坐了一会儿，什么也没有发生。\n");
    }
}

static void dorm_gossip(Game *g) {
    story_printf("\n第二天回到宿舍，你听见海鸥和飞羽正在谈论绣球。\n");
    story_printf("海鸥说，绣球总是喜欢占小便宜。她们转过头来问你是否认同。\n");
    story_printf("你意识到，这个问题似乎并不适合随便回答。\n");
    int r = choose("你怎么回应？", "认同", "不认同", "笑笑不接话（等待片刻后出现）");
    if (r == 1 || r == 2) {
        story_printf("\n话音落下，你突然感到身体不适。\n");
        apply_hp(g, -100);
    } else {
        g->honesty = clamp_int(g->honesty + 5, 0, 100);
        story_printf("\n你只是笑了笑，没有接话。\n诚信度+5。\n");
    }
}

static void ask_about_fallout(Game *g) {
    story_printf("\n下午，你想起海鸥和绣球曾经关系不错，便找人询问她们闹掰的原因。\n");
    int r = choose("你向谁询问？", "鸢尾", "茉莉", NULL);
    if (r == 1)
        story_printf("\n鸢尾想了想，说她听说绣球和海鸥相处时，经常会突然去找别人聊天。\n");
    else
        story_printf("\n茉莉回忆了一会儿，慢慢告诉你她知道的情况。\n");
    story_printf("绣球常常抛下海鸥去找其他人，也更喜欢和男生交流相处。\n");
    story_printf("海鸥渐渐觉得两个人相处不来，矛盾积累得越来越多，最后绝交了。\n");
    story_printf("你没有急着评价谁对谁错，只是记住了这件事。\n");
    add_openness(g, 1);
    g->social_points++;
}

static void ordinary_group_activity(Game *g) {
    story_printf("\n班主任安排了一次轻松的班级集体活动：大家一起布置教室、整理展示板。\n");
    story_printf("有人搬桌椅，有人贴装饰，还有人在旁边讨论应该把作品放在哪里。\n");
    int r = choose("你决定怎么参与？", "和同学一起布置", "负责整理材料", "先观察，等有人需要帮忙");
    if (r == 1) {
        story_printf("\n你加入了大家的讨论。中途还和几个人开了玩笑。\n");
        add_openness(g, 3);
        g->social_points += 2;
        apply_mood(g, 5);
    } else if (r == 2) {
        story_printf("\n你把材料分类整理好。有人向你道谢，你有些不好意思。\n");
        add_openness(g, 2);
        g->social_points++;
        apply_mood(g, 3);
    } else {
        story_printf("\n你没有急着加入，等到有人需要帮忙时才走过去。\n");
        add_openness(g, 1);
        g->social_points++;
    }
    ai_expand(g, "班级集体布置教室的活动刚刚结束。根据你选择的参与方式，描写她和同学之间一段轻松、自然的后续互动。不要新增好感或数值变化。");
}

static void solo_scene(Game *g) {
    story_printf("\n放学后，你没有立刻回家，而是在校园里独自走了一会儿。\n");
    story_printf("教学楼逐渐安静下来。你戴上耳机，打开MP3，让熟悉的音乐陪着自己。\n");
    story_printf("你想起最近发生的事情，也想起自己并不总需要和别人待在一起。\n");
    int r = choose("接下来你想做什么？", "去图书馆读一会儿书", "在天台坐一会儿", "直接回家休息");
    if (r == 1) {
        story_printf("\n你在图书馆读了一会儿书，心情平静下来。\n");
        apply_mood(g, 4);
        g->study_points++;
        if (g->reading_cards == 0 && rand_between(1, 100) <= 25) {
            g->reading_cards++;
            story_printf("你在借阅活动中获得一张阅读卡。\n");
        }
    } else if (r == 2) {
        rooftop(g);
    } else {
        story_printf("\n你收好MP3，慢慢回家。\n");
        apply_mood(g, 2);
    }
    ai_expand(g, "集体活动之后，你选择独自留在校园一会儿，并根据她刚才的选择去了图书馆、天台或直接回家。描写这段独处时的环境和思绪，保留她内敛的性格，不添加新规则或重大事件。");
}

static void jasmine_daily(Game *g) {
    story_printf("\n课间，茉莉和飞羽转过身来和你说话。三个人聊起课堂上的小事，\n");
    story_printf("话题不知不觉变成了最近流行的动画和老师布置的作业。\n");
    int r = choose("茉莉拿着一道题来问你，你怎么做？", "教她做题", "告诉她自己现在想先完成作业", NULL);
    if (r == 1) {
        story_printf("\n你耐心地讲解步骤。茉莉听懂后松了口气，飞羽也凑过来看了一眼。\n");
        add_openness(g, 2);
        g->study_points++;
        g->social_points++;
        if (rand_between(1, 100) <= 25) {
            g->grade[MATH] = clamp_int(g->grade[MATH] + 1, g->grade_min[MATH], g->grade_max[MATH]);
            story_printf("讲题也帮你理清了思路，数学学习状态略有改善。\n");
        }
    } else {
        story_printf("\n茉莉点点头，没有勉强你。你继续完成自己的作业。\n");
        g->study_points++;
    }
    if (g->jasmine_route_open) {
        if (rand_between(1, 100) <= 45) {
            add_affection(&g->affection_jasmine, 100, 1);
            story_printf("你们相处得很自然。\n");
        }
        if (rand_between(1, 100) <= 35) {
            add_affection(&g->affection_feiyu, 100, 1);
        }
    }
}

static void clover_daily(Game *g) {
    if (rand_between(1, 100) <= 65) {
        story_printf("\n课间，茉莉和四叶草几乎同时拿着题目朝你走来。\n");
        story_printf("两人都希望你能先替自己看一看。\n");
        int r = choose("你先帮助谁？", "茉莉", "四叶草", NULL);
        if (r == 1) {
            g->jasmine_help_count++;
            story_printf("\n你先替茉莉讲解题目。她向你道谢，四叶草安静地回到了座位。\n");
            add_openness(g, 1);
            g->social_points++;
        } else {
            story_printf("\n你先替四叶草检查题目。她和你讨论了几分钟，随后露出轻松的表情。\n");
            add_openness(g, 2);
            g->study_points++;
            add_affection(&g->affection_clover, g->clover_cap, 1);
        }
    } else {
        story_printf("\n课间没有人来问你题目。你整理好自己的笔记，准备下一节课。\n");
    }

    story_printf("\n课余时间，你还是主动去找四叶草聊了一会儿。\n");
    add_openness(g, 2);
    g->social_points++;

    if (rand_between(1, 100) <= 55) {
        story_printf("\n你刚在四叶草旁边坐下，鸢尾便拿着一叠资料走到萱草桌边，低声问她上次整理的班级材料放在哪里。\n");
        story_printf("萱草把资料夹递给她，语气客气而平静。鸢尾道了谢，没有像从前那样顺势聊起别的话题，很快便回到自己的座位。\n");
        story_printf("四叶草看了她们一眼，又把注意力放回你们正在讨论的题目上。你没有插话，只隐约感觉到她们之间少了些过去的熟稔。\n");
        ai_expand(g, "你正在主动找四叶草聊天。此时鸢尾拿着班级资料来找同桌萱草核对材料，萱草礼貌、平静地回应；两人没有争吵，也没有和好，只显出不再像从前亲近的距离。你在旁边自然地注意到这一幕，随后继续和四叶草讨论题目。续写细微动作和自然对话，不改变任何关系或数值。");
    }

    if (g->jasmine_help_count > 3 && g->clover_route_open) {
        story_printf("\n四叶草最近明显安静了许多。她似乎有些在意你总被茉莉叫去帮忙。\n");
        story_printf("你注意到她的心情低落（限时状态）。\n");
        int choice = choose("四叶草终于问你：你是不是更愿意陪茉莉？", 
                            "坚定告诉她自己更喜欢四叶草", "回避问题", NULL);
        if (choice == 1) {
            story_printf("\n你郑重地告诉四叶草，自己更喜欢她，也一直愿意主动来找她。\n");
            add_affection(&g->affection_clover, 105, 5);
            g->clover_cap = 105;
            story_printf("四叶草的神情终于缓和了一些。\n好感+5。\n");
        } else {
            story_printf("\n你没有给出明确答复。四叶草点点头，从那之后不再主动与你讨论题目。\n");
            g->clover_route_open = 0;
            story_printf("此后，你们之间的交流逐渐减少。\n");
        }
        g->jasmine_help_count = -999; /* 防止同一事件重复触发 */
    }
}

static void iris_mp3(Game *g) {
    story_printf("\n冬天，下雪了。轮到你们班负责校园卫生。\n");
    story_printf("聊天时，鸢尾告诉其他同学你带了MP3。她觉得这只是一件小事。\n");
    story_printf("但你买MP3是因为睡眠障碍，希望在学校听音乐缓解状态。\n");
    story_printf("你不喜欢自己的私人事情被随口告诉别人。你觉得这像是一种背叛，\n");
    story_printf("却又不太擅长坦率地表达自己的边界。\n");
    story_printf("鸢尾察觉到你的不快，却没有立刻解释。你们之间的话题停在一个有些尴尬的地方。\n");

    int r = choose("你准备怎么面对鸢尾？", "主动找鸢尾说明原因，并提出和好", "冷战", NULL);
    if (r == 1) {
        apply_hp(g, -30);
        g->iris_cap = 80;
        story_printf("\n你主动找鸢尾说明了原因，也表达了愿意和好的想法。\n");
        story_printf("鸢尾沉默了一会儿，随后认真向你道歉。她承认自己没有考虑到你的感受，也不该把你的私事随口告诉别人。\n");
        story_printf("你们没有立刻恢复到从前，但至少重新开始认真听对方说话。\n");
    } else {
        add_affection(&g->affection_iris, 110, -5);
        g->iris_cap = 110;
        story_printf("\n你选择冷战。鸢尾没有再主动打扰你。\n");
    }

    story_printf("\n元旦到了。\n");
    if (r == 1) {
        story_printf("你给鸢尾写了信。你们一起观看元旦节目，气氛比之前轻松了一些。\n");
        story_printf("鸢尾好感+5。\n");
        add_affection(&g->affection_iris, g->iris_cap, 5);
    } else {
        story_printf("你没有再给鸢尾写信。节目开始时，你想起第一学期的元旦：\n");
        story_printf("那时你们坐在一起看节目，鸢尾还曾给你剥瓜子。\n");
        story_printf("如今你们之间安静了许多。\n");
        int m = choose("元旦之后，你决定？", "找鸢尾和好", "继续冷战", NULL);
        if (m == 1) {
            add_affection(&g->affection_iris, g->iris_cap, 20);
            story_printf("\n你主动找鸢尾和好。她先听你把话说完，随后才认真向你道歉。\n");
            story_printf("她承认自己当时把事情想得太简单，没有顾及你的感受。你们终于把这件事说开，重新和好了。\n");
            story_printf("鸢尾好感+20。\n");
        } else {
            story_printf("\n你仍然不愿意和好。沉重的情绪压得你喘不过气。\n");
            apply_hp(g, -100);
        }
    }
}

static void dream_and_sleep(Game *g) {
    if (rand_between(1, 100) <= 30) {
        story_printf("\n夜里，你又睡得不太安稳。醒来时，梦里的画面已经变得零碎。\n");
        apply_mood(g, -rand_between(1, 4));
        if (rand_between(1, 100) <= 45) {
            story_printf("第二天，你想起了梦里的一些细节。\n");
            if (g->affection_iris >= 60 || g->affection_jasmine >= 60 ||
                g->affection_clover >= 60) {
                int r = choose("今天聊天时，你要向亲近的人讲起这个梦吗？",
                               "讲一讲", "暂时不提", NULL);
                if (r == 1) {
                    story_printf("\n对方认真听你讲完。她的回应符合你们平时相处的方式，\n");
                    story_printf("没有急着下结论，只是陪你聊了一会儿。\n");
                    add_openness(g, 1);
                    g->dream_told_count++;
                }
            }
        }
    } else {
        story_printf("\n昨晚睡得还算安稳。你按时起身，开始新的一日。\n");
    }
}

static void study_action(Game *g) {
    int r = choose("复习周：你今天想怎么安排？",
                   "认真复习一门科目", "阅读或做题", "休息、听音乐或普通社交");
    if (r == 1) {
        int s = choose("选择复习科目：1化学 2数学 3语文", "化学", "数学", "语文");
        if (s == 1) g->grade[CHEM] += 2;
        else if (s == 2) {
            g->grade[MATH] += 2;
            if (rand_between(1, 100) <= 20) {
                g->draftbooks++;
                story_printf("你自己写数学题时，意外获得一本草稿本。\n");
            }
        } else g->grade[CHINESE] += 2;
        g->study_points += 2;
        story_printf("\n你认真复习了一段时间，相关科目的学习状态有所改善。\n");
    } else if (r == 2) {
        int s = choose("选择练习科目：1英语 2物理 3生物", "英语", "物理", "生物");
        if (s == 1) g->grade[ENGLISH] += 2;
        else if (s == 2) g->grade[PHYSICS] += 2;
        else g->grade[BIOLOGY] += 2;
        g->study_points++;
        if (s == 1 && rand_between(1, 100) <= 20) {
            g->reading_cards++;
            story_printf("你在阅读活动中获得一张阅读卡。\n");
        }
    } else {
        story_printf("\n你为自己留出了一段休息时间。音乐让你放松下来。\n");
        apply_mood(g, 4);
        add_openness(g, 1);
    }
    for (int i = 0; i < 6; i++)
        g->grade[i] = clamp_int(g->grade[i], g->grade_min[i], g->grade_max[i]);
}

static void use_items(Game *g) {
    for (;;) {
        printf("\n%s【背包】%s\n", C_TITLE, C_RESET);
        printf("1.《小王子》%s\n", g->little_prince ? "（持有）" : "（无）");
        printf("2.阅读卡 × %d\n", g->reading_cards);
        printf("3.草稿本 × %d\n", g->draftbooks);
        printf("4.《学姐笔记》%s\n", g->notebook_owned ? (g->notebook_used ? "（已使用）" : "（持有）") : "（无）");
        printf("0.返回\n> ");
        fflush(stdout);
        char buf[32];
        if (!fgets(buf, sizeof(buf), stdin)) return;
        if (buf[0] == 's' || buf[0] == 'S') {
            printf(save_game(g) ? "已保存到 xueyuan_diary.sav。\n" : "存档失败，请检查目录权限。\n");
            continue;
        }
        if (buf[0] == 'l' || buf[0] == 'L') {
            if (load_game(g)) printf("读档成功。当前状态已恢复。\n");
            else printf("没有找到有效存档。\n");
            continue;
        }
        if (buf[0] == 'b' || buf[0] == 'B') {
            printf("你已经在背包中。\n");
            continue;
        }
        int n = atoi(buf);
        if (n == 0) return;
        if (n == 1 && g->little_prince) {
            g->grade[ENGLISH] = 110;
            g->little_prince = 0;
            printf("你使用了《小王子》。\n");
        } else if (n == 2 && g->reading_cards > 0) {
            g->reading_cards--;
            g->grade[CHINESE] = clamp_int(g->grade[CHINESE] + 10, g->grade_min[CHINESE], g->grade_max[CHINESE]);
            printf("你使用了阅读卡。\n");
        } else if (n == 3 && g->draftbooks > 0) {
            g->draftbooks--;
            g->grade[MATH] = clamp_int(g->grade[MATH] + 5, g->grade_min[MATH], g->grade_max[MATH]);
            printf("你使用了草稿本。\n");
        } else if (n == 4 && g->notebook_owned && !g->notebook_used) {
            g->notebook_used = 1;
            for (int i = 0; i < 6; i++) {
                if (i != CHEM) {
                    int boosted = (g->grade[i] * 120 + 50) / 100;
                    g->grade[i] = clamp_int(boosted, g->grade_min[i], g->grade_max[i]);
                }
            }
            printf("你使用了《学姐笔记》。\n");
        } else {
            printf("当前没有可使用的该道具，或该道具已经使用过。\n");
        }
        for (int i = 0; i < 6; i++)
            g->grade[i] = clamp_int(g->grade[i], g->grade_min[i], g->grade_max[i]);
    }
}

static void comfort_event(Game *g) {
    if (g->mood >= 40 || g->comfort_cooldown > 0) return;
    story_printf("\n最近你的心情有些低落。有人注意到了你的状态。\n");
    int weights[3] = {g->affection_iris, g->affection_jasmine, g->affection_clover};
    int ids[3] = {0, 1, 2};
    int total = 0;
    for (int i = 0; i < 3; i++) {
        if (i == 1 && !g->jasmine_route_open) weights[i] = 0;
        if (i == 2 && !g->clover_route_open) weights[i] = 0;
        if (weights[i] < 50) weights[i] = 0;
        total += weights[i];
    }
    if (total <= 0) return;
    int pick = rand_between(1, total);
    int who = 0;
    for (int i = 0; i < 3; i++) {
        pick -= weights[i];
        if (pick <= 0) { who = ids[i]; break; }
    }
    int gain = rand_between(4, 10);
    if (who == 0) story_printf("鸢尾没有追问原因，只是陪你坐了一会儿。\n");
    else if (who == 1) story_printf("茉莉有些笨拙地安慰你，飞羽也在旁边陪着。\n");
    else story_printf("四叶草轻声问你是不是最近太累了。\n");
    apply_mood(g, gain);
    story_printf("心情+%d。\n", gain);
    g->comfort_cooldown = 2;
}

static void exam_and_results(Game *g) {
    story_printf("\n考试周到了。你按照之前的安排完成了考试。\n");
    story_printf("本次成绩会结合复习投入、道具和当前学习状态结算。\n");
    for (int i = 0; i < 6; i++) {
        int bonus = g->study_points / 3;
        if (bonus > 8) bonus = 8;
        g->grade[i] = clamp_int(g->grade[i] + bonus, g->grade_min[i], g->grade_max[i]);
    }
    if (!g->little_prince && g->grade[ENGLISH] < 110) {
        /* 《小王子》使用前已直接设置成绩；这里不再重复处理。 */
    }
    story_printf("\n【第三学期期末成绩】\n");
    int sum = 0;
    for (int i = 0; i < 6; i++) {
        story_printf("%s：%d\n", g->subjects[i], g->grade[i]);
        sum += g->grade[i];
    }
    story_printf("总分：%d\n", sum);
    story_printf("班级排名：前%d名（根据本学期学习表现生成的游戏内结果）\n",
           sum >= 530 ? 5 : (sum >= 490 ? 10 : (sum >= 450 ? 15 : 20)));

    if (!g->clover_route_open && g->affection_clover >= 50) {
        g->affection_clover = clamp_int(g->affection_clover - 50, 0, 150);
        story_printf("\n学期末，你想起这段时间的相处，四叶草的态度似乎比以前疏远了。\n");
    }
    story_printf("\n学期末，教室渐渐空了下来。你回想起这段时间发生的事情。\n");
    story_printf("你和一些人变得更亲近，也学会了在独处和交往之间找到自己的节奏。\n");
    story_printf("%s━━━━━━━━━━ 第三学期结束 ━━━━━━━━━━%s\n", C_TITLE, C_RESET);
    g->semester_finished = 1;
}

static void run_game(Game *g) {
    if (g->progress_stage <= 0) { second_semester_opening(g); g->progress_stage = 1; }
    if (g->dead) return;
    if (g->progress_stage <= 1) { lunch_event(g); g->progress_stage = 2; }
    if (g->dead) return;
    if (g->progress_stage <= 2) { dorm_return_event(g); g->progress_stage = 3; }
    if (g->dead) return;
    if (g->progress_stage <= 3) { yulan_market(g); g->progress_stage = 4; }
    if (g->dead) return;
    if (g->progress_stage <= 4) { xiuqiu_partner(g); g->progress_stage = 5; }
    if (g->dead) return;
    if (g->progress_stage <= 5) { sports_class(g); g->progress_stage = 6; }
    if (g->dead) return;
    if (g->progress_stage <= 6) { second_semester_free_days(g); g->progress_stage = 7; }
    if (g->dead) return;
    if (g->progress_stage <= 7) { xiuqiu_partner_followup(g); g->progress_stage = 8; }
    if (g->dead) return;
    if (g->progress_stage <= 8) { second_semester_end(g); g->progress_stage = 9; }
    if (g->progress_stage <= 9) { summer_break(g); g->progress_stage = 10; }
    if (g->dead) return;
    if (g->progress_stage <= 10) { intro(g); g->progress_stage = 11; }
    if (g->dead) return;
    if (g->progress_stage <= 11) { dorm_gossip(g); g->progress_stage = 12; }
    if (g->dead) return;
    if (g->progress_stage <= 12) { ask_about_fallout(g); g->progress_stage = 13; }
    if (g->progress_stage <= 13) { ordinary_group_activity(g); g->progress_stage = 14; }
    if (g->progress_stage <= 14) { solo_scene(g); g->progress_stage = 15; }
    if (g->dead) return;

    if (g->progress_stage <= 15) {
        story_printf("\n接下来几周，课间和放学后的相处逐渐多了起来。\n");
        for (int day = 1; day <= 5 && !g->dead; day++) {
            story_printf("\n%s【第三学期 · 校园日常 %d】%s\n", C_TITLE, day, C_RESET);
            char daily_scene[512];
            snprintf(daily_scene, sizeof(daily_scene), "第三学期第%d天。%s", day,
                g->focus_character == 0
                ? "你与茉莉、飞羽课间相处的普通日常。茉莉表达笨拙，飞羽友善；你逐渐熟悉她们的相处节奏。可以穿插鸢尾自然地问你一道作业或借还笔记，让她在日常中多一些存在感；不得提前为MP3事件道歉，也不得改变既定关系或添加重大冲突。"
                : "你在课余时间主动找四叶草聊天的普通日常。四叶草和萱草同桌；你对四叶草仍有好感，但两人相处自然克制。可让鸢尾和萱草在教室另一侧有简短、礼貌但略显疏远的资料交流，不能争吵或和好。不得改变既定关系或添加重大冲突。");
            ai_expand(g, daily_scene);
            if (day == 2) {
                story_printf("\n第二节课前，鸢尾把笔记本往你这边推了推，问你能不能和她核对一处课堂笔记。你们低声对了几句，她看着你写得整齐的页边批注，笑着说你现在记笔记比以前认真多了。\n");
            } else if (day == 4) {
                story_printf("\n放学铃响后，鸢尾收拾好书本，问你要不要一起走到校门口。路上她说起新班主任布置的事，你顺着话题和她聊了几句。她没有追问你不愿提起的事，只在分别时提醒你第二天别忘了带练习册。\n");
            }
            if (g->focus_character == 0) jasmine_daily(g);
            else clover_daily(g);
        }
        g->progress_stage = 16;
    }
    if (g->dead) return;
    if (g->progress_stage <= 16) { iris_mp3(g); g->progress_stage = 17; }
    if (g->dead) return;
    if (g->progress_stage <= 17) { dream_and_sleep(g); comfort_event(g); g->progress_stage = 18; }
    if (g->dead) return;

    if (g->progress_stage <= 18) {
        story_printf("\n接下来进入考试前两周的复习期。你可以自由安排学习、阅读、做题或休息。\n");
        for (int day = 1; day <= 6; day++) {
            story_printf("\n【复习安排 %d】\n", day);
            study_action(g);
            if (g->dead) return;
            if (day == 2 || day == 5) {
                story_printf("\n你获得了一段自由支配的时间，可以去天台休息。\n");
                if (choose("是否去天台？", "去天台", "留在教室", NULL) == 1) rooftop(g);
            }
            if (day == 3) use_items(g);
            if (g->comfort_cooldown > 0) g->comfort_cooldown--;
            comfort_event(g);
            if (g->dead) return;
        }
        use_items(g);
        g->progress_stage = 19;
    }
    if (g->progress_stage <= 19) { exam_and_results(g); g->progress_stage = 20; }
}

int main(void) {
    /* stdout 被网页服务重定向到管道时默认会全缓冲；关闭缓冲确保剧情即时送达网页。 */
    setvbuf(stdout, NULL, _IONBF, 0);
    Game game;
    srand((unsigned int)time(NULL));
    init_game(&game);
    active_game = &game;

    printf("%s╔══════════════════════════════════════════════════════╗%s\n", C_TITLE, C_RESET);
    printf("%s║                    学 院 日 记                       ║%s\n", C_TITLE, C_RESET);
    printf("%s║             校园生活 · 规则怪谈 · 文字冒险            ║%s\n", C_TITLE, C_RESET);
    printf("%s╚══════════════════════════════════════════════════════╝%s\n", C_TITLE, C_RESET);
    printf("HP或心情归零会触发死亡结局。\n");
    #ifdef ENABLE_AI
    if (getenv("DEEPSEEK_API_KEY")) printf("%sAI叙事：已启用（DeepSeek Responses API）%s\n", C_GOOD, C_RESET);
    else printf("%sAI叙事：未检测到 DEEPSEEK_API_KEY，将使用内置剧情。%s\n", C_DIM, C_RESET);
#else
    printf("AI叙事：当前为离线构建。\n");
#endif
    printf("1. 开始新游戏\n2. 读取存档\n> ");
    char startbuf[32];
    if (fgets(startbuf, sizeof(startbuf), stdin) && atoi(startbuf) == 2) {
        if (load_game(&game)) printf("存档读取成功。\n");
        else printf("没有找到存档，将开始新游戏。\n");
    }
    pause_line();

    run_game(&game);

    line();
    if (game.dead) {
        printf("游戏结束：你未能平安度过校园生活。\n");
    } else if (game.semester_finished) {
        printf("游戏结束：第三学期完成。\n");
    } else {
        printf("游戏结束。\n");
    }
    show_status(&game);
#ifdef ENABLE_AI
    if (curl_ready) curl_global_cleanup();
#endif
    printf("\n感谢游玩《学院日记》。\n");
    return 0;
}
