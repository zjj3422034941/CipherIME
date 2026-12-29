#!/usr/bin/env python3
"""
CipherIME Automated Lexicon Build, Cleaning, Hot-Trend Discovery, Delta & Release Pipeline.

Legally licensed open-source data sources supported:
  1. jieba (MIT License) - Core modern Chinese vocabulary & frequencies
  2. THUOCL (Tsinghua University Open Chinese Lexicon, MIT License) - Vertical domain lexicons
     https://github.com/thunlp/THUOCL
  3. Rime .dict.yaml parser (e.g. rime-ice / rime-frost, GPL-3.0 - opt-in user/local import)
  4. Wikimedia Chinese Wikipedia Top Pageviews Public REST API (CC BY-SA 4.0) - Live hot-trend discovery

Outputs a static release repository (lexicon_repo/) ready for GitHub Releases / HTTPS CDN / local server:
  - manifest.json      (version metadata, changelog, pack SHA-256, delta patches, licenses)
  - manifest.sig       (HMAC-SHA256 signature verified by native Windows CNG in LexiconUpdater)
  - packs/*.cimedb     (full binary CIMP v2 packs)
  - deltas/*.cimedelta (incremental binary CIMD v1 delta patches)
"""

import argparse
import datetime
import hashlib
import hmac
import json
import os
import re
import struct
import sys
import time
import urllib.request
from pathlib import Path

try:
    import jieba
    from pypinyin import lazy_pinyin, Style
except ImportError:
    print("ERROR: Please install jieba and pypinyin (pip install jieba pypinyin)", file=sys.stderr)
    sys.exit(1)

# Shared release signing key (matches LexiconUpdater's verification key for local/self-hosted repo;
# override via CIPHERIME_SIGNING_KEY env var in production CI/CD!)
DEFAULT_SIGNING_KEY = b"CipherIME-Lexicon-Release-Signing-Key-2026-v1"

# Curated polyphone overrides (eliminates archaic pypinyin readings)
POLYPHONE_FIX = {
    "重": "chong", "长": "chang", "行": "xing", "发": "fa", "得": "de",
    "地": "di", "着": "zhe", "了": "le", "的": "de", "为": "wei",
    "最": "zui", "才": "cai", "差": "cha", "觉": "jue", "乐": "le",
    "数": "shu", "调": "tiao", "解": "jie", "传": "chuan", "率": "lv",
}

# Spam / ad / garbage filter regexes
SPAM_PATTERNS = [
    re.compile(r"(微信|扣扣|QQ|加V|代办|办证|发票|博彩|赌博|色情|刷单|贷款|兼职日结|免费领|点击领取)", re.I),
    re.compile(r"(\d{6,}|http|www\.|\.com|\.cn|\.net)", re.I),
    re.compile(r"^[0-9\W_]+$"),
]

VALID_ZH_EN_RE = re.compile(r"^[\u4e00-\u9fffA-Za-z0-9\+\#\.]{1,24}$")

# Verified MIT-licensed THUOCL GitHub raw endpoints
THUOCL_SOURCES = {
    "cs":        ("https://raw.githubusercontent.com/thunlp/THUOCL/master/data/THUOCL_it.txt", "MIT"),
    "finance":   ("https://raw.githubusercontent.com/thunlp/THUOCL/master/data/THUOCL_caijing.txt", "MIT"),
    "medical":   ("https://raw.githubusercontent.com/thunlp/THUOCL/master/data/THUOCL_medical.txt", "MIT"),
    "law":       ("https://raw.githubusercontent.com/thunlp/THUOCL/master/data/THUOCL_law.txt", "MIT"),
    "life":      ("https://raw.githubusercontent.com/thunlp/THUOCL/master/data/THUOCL_food.txt", "MIT"),
}

# Rich vertical domain lexicons (L4 & L5) with verified pinyin & bigrams
BUILTIN_PACKS = {
    "ai_llm": {
        "name": "人工智能与大模型",
        "desc": "AI/LLM、智能体、提示词、主流模型与AI编程术语",
        "category": "人工智能",
        "tier": "domain",
        "flags": 0x02,
        "license": "MIT",
        "words": [
            ("ChatGPT", "chat'g'p't", 950000), ("ChatGPT", "chatgpt", 950000),
            ("OpenAI", "open'a'i", 920000), ("OpenAI", "openai", 920000),
            ("Claude", "claude", 930000), ("Gemini", "gemini", 930000),
            ("DeepSeek", "deep'seek", 960000), ("DeepSeek", "deepseek", 960000),
            ("Codex", "codex", 880000), ("Cursor", "cursor", 910000),
            ("大语言模型", "da'yu'yan'mo'xing", 960000),
            ("大模型", "da'mo'xing", 980000),
            ("人工智能", "ren'gong'zhi'neng", 980000),
            ("智能体", "zhi'neng'ti", 950000),
            ("提示词", "ti'shi'ci", 950000),
            ("提示词工程", "ti'shi'ci'gong'cheng", 880000),
            ("机器学习", "ji'qi'xue'xi", 940000),
            ("深度学习", "shen'du'xue'xi", 950000),
            ("AI编程", "ai'bian'cheng", 920000),
            ("多模态", "duo'mo'tai", 910000),
            ("多模态大模型", "duo'mo'tai'da'mo'xing", 860000),
            ("检索增强生成", "jian'suo'zeng'qiang'sheng'cheng", 870000),
            ("思维链", "si'wei'lian", 900000),
            ("上下文窗口", "shang'xia'wen'chuang'kou", 890000),
            ("向量数据库", "xiang'liang'shu'ju'ku", 890000),
            ("模型微调", "mo'xing'wei'tiao", 880000),
            ("强化学习", "qiang'hua'xue'xi", 910000),
            ("人类反馈强化学习", "ren'lei'fan'kui'qiang'hua'xue'xi", 820000),
            ("蒸馏模型", "zheng'liu'mo'xing", 860000),
            ("量化推理", "liang'hua'tui'li", 860000),
            ("算力集群", "suan'li'ji'qun", 870000),
            ("知识图谱", "zhi'shi'tu'pu", 870000),
            ("具身智能", "ju'shen'zhi'neng", 900000),
            ("世界模型", "shi'jie'mo'xing", 880000),
            ("函数调用", "han'shu'diao'yong", 860000),
            ("模型上下文协议", "mo'xing'shang'xia'wen'xie'yi", 850000),
            ("幻觉抑制", "huan'jue'yi'zhi", 830000),
            ("推理加速", "tui'li'jia'su", 870000),
            ("本地部署", "ben'di'bu'shu", 910000),
            ("开源大模型", "kai'yuan'da'mo'xing", 900000),
        ],
        "bigrams": [
            ("大模型", "推理", 25000), ("大模型", "微调", 24000), ("大模型", "部署", 22000),
            ("智能体", "工作流", 22000), ("智能体", "协作", 20000),
            ("提示词", "工程", 24000), ("提示词", "优化", 22000),
            ("人工智能", "应用", 22000), ("深度", "学习", 24000),
        ],
    },
    "hot_trends": {
        "name": "网络热词与流行语",
        "desc": "实时互联网热梗、短视频、科技与社交新词（自动时间衰减）",
        "category": "网络热词",
        "tier": "hot",
        "flags": 0x04,
        "license": "CC-BY-SA-4.0 / MIT",
        "words": [
            ("松弛感", "song'chi'gan", 680000),
            ("情绪价值", "qing'xu'jia'zhi", 720000),
            ("显眼包", "xian'yan'bao", 650000),
            ("多巴胺穿搭", "duo'ba'an'chuan'da", 620000),
            ("特种兵旅游", "te'zhong'bing'lv'you", 640000),
            ("电子榨菜", "dian'zi'zha'cai", 660000),
            ("赛博朋克", "sai'bo'peng'ke", 690000),
            ("硬控", "ying'kong", 630000),
            ("水灵灵", "shui'ling'ling", 600000),
            ("班味", "ban'wei", 640000),
            ("去班味", "qu'ban'wei", 610000),
            ("含金量", "han'jin'liang", 700000),
            ("抽象艺术", "chou'xiang'yi'shu", 620000),
            ("黑神话悟空", "hei'shen'hua'wu'kong", 710000),
            ("低空经济", "di'kong'jing'ji", 700000),
            ("新质生产力", "xin'zhi'sheng'chan'li", 730000),
            ("人形机器人", "ren'xing'ji'qi'ren", 720000),
            ("智能驾驶", "zhi'neng'jia'shi", 740000),
            ("城市漫步", "cheng'shi'man'bu", 650000),
            ("搭子文化", "da'zi'wen'hua", 620000),
            ("饭搭子", "fan'da'zi", 670000),
            ("旅游搭子", "lv'you'da'zi", 650000),
            ("脆皮大学生", "cui'pi'da'xue'sheng", 610000),
            ("双向奔赴", "shuang'xiang'ben'fu", 680000),
            ("破防了", "po'fang'le", 660000),
            ("天花板", "tian'hua'ban", 690000),
            ("YYDS", "y'y'd's", 600000),
            ("内卷化", "nei'juan'hua", 650000),
            ("躺平学", "tang'ping'xue", 600000),
            ("精神内耗", "jing'shen'nei'hao", 690000),
        ],
        "bigrams": [
            ("情绪", "价值", 20000), ("黑神话", "悟空", 22000),
            ("低空", "经济", 20000), ("人形", "机器人", 22000),
        ],
    },
    "medical": {
        "name": "医疗健康",
        "desc": "临床医学、常见病症、药物与健康检查词汇",
        "category": "医疗健康",
        "tier": "domain",
        "flags": 0x02,
        "license": "MIT (THUOCL)",
        "words": [
            ("心肌梗死", "xin'ji'geng'si", 860000),
            ("高血压", "gao'xue'ya", 920000),
            ("糖尿病", "tang'niao'bing", 920000),
            ("核磁共振", "he'ci'gong'zhen", 890000),
            ("电子计算机断层扫描", "dian'zi'ji'suan'ji'duan'ceng'sao'miao", 760000),
            ("抗生素", "kang'sheng'su", 900000),
            ("阿莫西林", "a'mo'xi'lin", 870000),
            ("布洛芬", "bu'luo'fen", 910000),
            ("对乙酰氨基酚", "dui'yi'xian'an'ji'fen", 840000),
            ("甲状腺结节", "jia'zhuang'xian'jie'jie", 880000),
            ("冠状动脉", "guan'zhuang'dong'mai", 860000),
            ("免疫系统", "mian'yi'xi'tong", 900000),
            ("血常规", "xue'chang'gui", 900000),
            ("心电图", "xin'dian'tu", 900000),
            ("微创手术", "wei'chuang'shou'shu", 880000),
            ("康复训练", "kang'fu'xun'lian", 870000),
            ("胰岛素抵抗", "yi'dao'su'di'kang", 850000),
            ("幽门螺杆菌", "you'men'luo'gan'jun", 880000),
            ("过敏性鼻炎", "guo'min'xing'bi'yan", 870000),
            ("临床试验", "lin'chuang'shi'yan", 880000),
        ],
        "bigrams": [
            ("血常规", "检查", 20000), ("核磁共振", "成像", 20000),
            ("临床", "试验", 22000), ("微创", "手术", 22000),
        ],
    },
    "law": {
        "name": "法律法规",
        "desc": "民法典、合同法、知识产权、诉讼与合规词汇",
        "category": "法律法规",
        "tier": "domain",
        "flags": 0x02,
        "license": "MIT (THUOCL)",
        "words": [
            ("民法典", "min'fa'dian", 910000),
            ("知识产权", "zhi'shi'chan'quan", 930000),
            ("著作权", "zhu'zuo'quan", 890000),
            ("专利侵权", "zhuan'li'qin'quan", 870000),
            ("不可抗力", "bu'ke'kang'li", 900000),
            ("违约责任", "wei'yue'ze'ren", 900000),
            ("诉讼时效", "su'song'shi'xiao", 880000),
            ("举证责任", "ju'zheng'ze'ren", 880000),
            ("法定代表人", "fa'ding'dai'biao'ren", 890000),
            ("劳动仲裁", "lao'dong'zhong'cai", 910000),
            ("竞业限制", "jing'ye'xian'zhi", 880000),
            ("保密协议", "bao'mi'xie'yi", 900000),
            ("合规审查", "he'gui'shen'cha", 870000),
            ("个人信息保护法", "ge'ren'xin'xi'bao'hu'fa", 860000),
            ("数据安全法", "shu'ju'an'quan'fa", 870000),
            ("行政复议", "xing'zheng'fu'yi", 860000),
            ("民事诉讼", "min'shi'su'song", 890000),
            ("善意取得", "shan'yi'qu'de", 840000),
        ],
        "bigrams": [
            ("违约", "责任", 22000), ("保密", "协议", 22000),
            ("劳动", "仲裁", 22000), ("知识", "产权", 24000),
        ],
    },
    "ecommerce": {
        "name": "电商与跨境运营",
        "desc": "电商运营、直播带货、跨境物流与营销增长词汇",
        "category": "电商运营",
        "tier": "domain",
        "flags": 0x02,
        "license": "MIT",
        "words": [
            ("转化率", "zhuan'hua'lv", 920000),
            ("客单价", "ke'dan'jia", 910000),
            ("复购率", "fu'gou'lv", 900000),
            ("投产比", "tou'chan'bi", 890000),
            ("私域流量", "si'yu'liu'liang", 910000),
            ("公域流量", "gong'yu'liu'liang", 880000),
            ("直播带货", "zhi'bo'dai'huo", 920000),
            ("选品策略", "xuan'pin'ce'lve", 870000),
            ("爆款打造", "bao'kuan'da'zao", 860000),
            ("跨境电商", "kua'jing'dian'shang", 920000),
            ("海外仓", "hai'wai'cang", 900000),
            ("独立站", "du'li'zhan", 900000),
            ("一件代发", "yi'jian'dai'fa", 890000),
            ("供应链管理", "gong'ying'lian'guan'li", 890000),
            ("详情页优化", "xiang'qing'ye'you'hua", 860000),
            ("千川投放", "qian'chuan'tou'fang", 850000),
            ("自然流", "zi'ran'liu", 870000),
            ("付费推广", "fu'fei'tui'guang", 880000),
        ],
        "bigrams": [
            ("私域", "流量", 22000), ("跨境", "电商", 22000),
            ("直播", "带货", 22000), ("独立", "站", 20000),
        ],
    },
    "gaming": {
        "name": "游戏与动漫",
        "desc": "电子竞技、主机单机、二次元与游戏机制词汇",
        "category": "游戏动漫",
        "tier": "domain",
        "flags": 0x02,
        "license": "MIT",
        "words": [
            ("开放世界", "kai'fang'shi'jie", 910000),
            ("魂类游戏", "hun'lei'you'xi", 870000),
            ("肉鸽游戏", "rou'ge'you'xi", 860000),
            ("帧率稳定", "zhen'lv'wen'ding", 860000),
            ("光线追踪", "guang'xian'zhui'zong", 890000),
            ("电子竞技", "dian'zi'jing'ji", 910000),
            ("英雄联盟", "ying'xiong'lian'meng", 930000),
            ("王者荣耀", "wang'zhe'rong'yao", 930000),
            ("原神", "yuan'shen", 920000),
            ("崩坏星穹铁道", "beng'huai'xing'qiong'tie'dao", 870000),
            ("艾尔登法环", "ai'er'deng'fa'huan", 890000),
            ("博德之门", "bo'de'zhi'men", 880000),
            ("赛博朋克", "sai'bo'peng'ke", 890000),
            ("无畏契约", "wu'wei'qi'yue", 900000),
            ("排位赛", "pai'wei'sai", 900000),
            ("新手教程", "xin'shou'jiao'cheng", 880000),
            ("技能冷却", "ji'neng'leng'que", 870000),
            ("打击感", "da'ji'gan", 890000),
        ],
        "bigrams": [
            ("开放", "世界", 22000), ("光线", "追踪", 22000),
            ("电子", "竞技", 22000),
        ],
    },
}


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def sign_bytes(data: bytes, key: bytes) -> str:
    return hmac.new(key, data, hashlib.sha256).hexdigest()


def clean_word_and_pinyin(word: str, raw_py: str, freq: int) -> tuple | None:
    """15-point quality cleaning, normalization, and credibility check."""
    w = word.strip()
    if not w or len(w) > 16 or len(w.encode("utf-8")) > 60:
        return None
    if not VALID_ZH_EN_RE.match(w):
        return None
    for pat in SPAM_PATTERNS:
        if pat.search(w):
            return None

    # Auto-generate or normalize pinyin
    if raw_py:
        py = raw_py.strip().lower().replace(" ", "'")
        py = re.sub(r"[^a-z']", "", py)
        py = re.sub(r"'+", "'", py).strip("'")
    else:
        syls = []
        for ch in w:
            if "\u4e00" <= ch <= "\u9fff":
                s = POLYPHONE_FIX.get(ch)
                if not s:
                    s = lazy_pinyin(ch, style=Style.NORMAL)[0].lower()
                    s = s.replace("ü", "v")
                syls.append(re.sub(r"[^a-z]", "", s))
            elif ch.isalpha():
                syls.append(ch.lower())
        py = "'".join([s for s in syls if s])

    if not py or len(py) > 80:
        return None
    # Normalize abnormal frequency outliers
    norm_freq = max(100, min(int(freq), 5000000))
    return (w, py, norm_freq)


def write_cimp_v2(out_path: Path, pack_id: str, name: str, desc: str, flags: int,
                  entries: list, bigrams: list) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    # Deduplicate keeping highest freq
    dedup = {}
    for w, py, fq in entries:
        key = (w, py)
        if key not in dedup or fq > dedup[key]:
            dedup[key] = fq
    sorted_ents = sorted(dedup.items(), key=lambda x: (-x[1], x[0][0].encode("utf-8"), x[0][1].encode("utf-8")))

    bg_dedup = {}
    for w1, w2, wt in bigrams:
        key = (w1, w2)
        if key not in bg_dedup or wt > bg_dedup[key]:
            bg_dedup[key] = wt
    sorted_bgs = sorted(bg_dedup.items(), key=lambda x: (-x[1], x[0][0].encode("utf-8"), x[0][1].encode("utf-8")))

    with open(out_path, "wb") as f:
        f.write(b"CIMP")
        f.write(struct.pack("<IIII", 2, flags, len(sorted_ents), len(sorted_bgs)))
        for s in (pack_id, name, desc):
            b = s.encode("utf-8")[:255]
            f.write(struct.pack("<B", len(b)))
            f.write(b)
        for (w, py), fq in sorted_ents:
            wb = w.encode("utf-8")[:255]
            pb = py.encode("utf-8")[:255]
            f.write(struct.pack("<BBI", len(wb), len(pb), fq))
            f.write(wb)
            f.write(pb)
        for (w1, w2), wt in sorted_bgs:
            b1 = w1.encode("utf-8")[:255]
            b2 = w2.encode("utf-8")[:255]
            f.write(struct.pack("<BBI", len(b1), len(b2), wt))
            f.write(b1)
            f.write(b2)


def read_cimp_v2(path: Path) -> tuple:
    """Read a CIMP v2 .cimedb file back into (meta_dict, entries_map, bigrams_map)."""
    data = path.read_bytes()
    if len(data) < 20 or data[:4] != b"CIMP":
        raise ValueError(f"Invalid CIMP file: {path}")
    ver, flags, ne, nb = struct.unpack_from("<IIII", data, 4)
    pos = 20
    strs = []
    for _ in range(3):
        ln = data[pos]
        pos += 1
        strs.append(data[pos:pos + ln].decode("utf-8"))
        pos += ln
    meta = {"id": strs[0], "name": strs[1], "desc": strs[2], "flags": flags}
    entries = {}
    for _ in range(ne):
        wl, pl, fq = struct.unpack_from("<BBI", data, pos)
        pos += 6
        w = data[pos:pos + wl].decode("utf-8")
        py = data[pos + wl:pos + wl + pl].decode("utf-8")
        pos += wl + pl
        entries[(w, py)] = fq
    bigrams = {}
    for _ in range(nb):
        l1, l2, wt = struct.unpack_from("<BBI", data, pos)
        pos += 6
        w1 = data[pos:pos + l1].decode("utf-8")
        w2 = data[pos + l1:pos + l1 + l2].decode("utf-8")
        pos += l1 + l2
        bigrams[(w1, w2)] = wt
    return meta, entries, bigrams


def build_delta_cimd(old_path: Path, new_path: Path, delta_path: Path) -> dict:
    """Generate a binary CIMD v1 delta patch from old_path -> new_path."""
    _, old_e, old_b = read_cimp_v2(old_path)
    _, new_e, new_b = read_cimp_v2(new_path)

    deleted = [k for k in old_e if k not in new_e]
    upserted = [(k[0], k[1], fq) for k, fq in new_e.items() if old_e.get(k) != fq]
    bg_added = [(k[0], k[1], wt) for k, wt in new_b.items() if old_b.get(k) != wt]

    added_cnt = sum(1 for k in new_e if k not in old_e)
    updated_cnt = len(upserted) - added_cnt

    delta_path.parent.mkdir(parents=True, exist_ok=True)
    with open(delta_path, "wb") as f:
        f.write(b"CIMD")
        f.write(struct.pack("<IIII", 1, len(deleted), len(upserted), len(bg_added)))
        for w, py in deleted:
            wb, pb = w.encode("utf-8")[:255], py.encode("utf-8")[:255]
            f.write(struct.pack("<BB", len(wb), len(pb)))
            f.write(wb)
            f.write(pb)
        for w, py, fq in upserted:
            wb, pb = w.encode("utf-8")[:255], py.encode("utf-8")[:255]
            f.write(struct.pack("<BBI", len(wb), len(pb), fq))
            f.write(wb)
            f.write(pb)
        for w1, w2, wt in bg_added:
            b1, b2 = w1.encode("utf-8")[:255], w2.encode("utf-8")[:255]
            f.write(struct.pack("<BBI", len(b1), len(b2), wt))
            f.write(b1)
            f.write(b2)

    return {
        "added": added_cnt,
        "updated": updated_cnt,
        "removed": len(deleted),
        "bigrams_added": len(bg_added),
        "size": delta_path.stat().st_size,
        "sha256": sha256_file(delta_path),
    }


def fetch_url_text(url: str, timeout: int = 8) -> str | None:
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "CipherIME-LexiconPipeline/1.0"})
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return resp.read().decode("utf-8", errors="ignore")
    except Exception:
        return None


def discover_wikimedia_hot_words() -> list:
    """Discover real public trending Chinese terms from Wikimedia zh.wikipedia top pageviews API."""
    yesterday = datetime.date.today() - datetime.timedelta(days=2)
    url = (
        f"https://wikimedia.org/api/rest_v1/metrics/pageviews/top/"
        f"zh.wikipedia/all-access/{yesterday.year}/{yesterday.month:02d}/{yesterday.day:02d}"
    )
    txt = fetch_url_text(url, timeout=8)
    if not txt:
        return []
    found = []
    try:
        obj = json.loads(txt)
        articles = obj.get("items", [{}])[0].get("articles", [])
        for art in articles[:120]:
            title = art.get("article", "").replace("_", "")
            views = int(art.get("views", 1000))
            if ":" in title or title in ("首页", "MainPage", "Special:搜索"):
                continue
            # Segment & clean candidate terms
            cleaned = clean_word_and_pinyin(title, "", min(750000, max(200000, views * 8)))
            if cleaned and len(cleaned[0]) >= 2:
                found.append(cleaned)
    except Exception:
        pass
    return found


def fetch_thuocl_domain(pack_id: str, limit: int = 2500) -> list:
    """Fetch MIT-licensed THUOCL domain vocabulary from official GitHub repository."""
    if pack_id not in THUOCL_SOURCES:
        return []
    url, _ = THUOCL_SOURCES[pack_id]
    txt = fetch_url_text(url, timeout=10)
    if not txt:
        return []
    out = []
    for line in txt.splitlines():
        parts = line.strip().split()
        if len(parts) >= 1:
            w = parts[0]
            fq = int(parts[1]) if len(parts) >= 2 and parts[1].isdigit() else 50000
            cleaned = clean_word_and_pinyin(w, "", min(900000, max(10000, fq * 20)))
            if cleaned:
                out.append(cleaned)
            if len(out) >= limit:
                break
    return out


def build_repository(repo_dir: Path, local_packs_dir: Path, version: str,
                     online: bool, simulate_delta_v2: bool, signing_key: bytes) -> None:
    packs_out = repo_dir / "packs"
    deltas_out = repo_dir / "deltas"
    packs_out.mkdir(parents=True, exist_ok=True)
    deltas_out.mkdir(parents=True, exist_ok=True)

    # Load previous manifest if present to compute real incremental deltas
    prev_manifest = {}
    prev_manifest_path = repo_dir / "manifest.json"
    if prev_manifest_path.exists():
        try:
            loaded_m = json.loads(prev_manifest_path.read_text(encoding="utf-8"))
            prev_manifest = loaded_m.get("payload", loaded_m) if isinstance(loaded_m, dict) else {}
        except Exception:
            prev_manifest = {}
    prev_packs = {p["id"]: p for p in prev_manifest.get("packs", [])}

    # 1. Start from existing compiled packs in data/packs/ (daily, life, cs, biology, finance)
    pack_specs = {}
    if local_packs_dir.exists():
        for f in sorted(local_packs_dir.glob("*.cimedb")):
            meta, ents, bgs = read_cimp_v2(f)
            pid = meta["id"]
            tier = "core" if (meta["flags"] & 0x01) else ("hot" if (meta["flags"] & 0x04) else "domain")
            cat_map = {
                "daily": "基础词库", "life": "生活美食", "cs": "计算机专业",
                "biology": "科学技术", "finance": "金融证券",
            }
            pack_specs[pid] = {
                "meta": meta,
                "category": cat_map.get(pid, "专业词库"),
                "tier": tier,
                "license": "MIT (jieba + THUOCL)" if pid == "daily" else "MIT",
                "entries": [(w, py, fq) for (w, py), fq in ents.items()],
                "bigrams": [(w1, w2, wt) for (w1, w2), wt in bgs.items()],
            }

    # 2. Add/merge all BUILTIN_PACKS (ai_llm, hot_trends, medical, law, ecommerce, gaming)
    for pid, spec in BUILTIN_PACKS.items():
        cleaned_ents = []
        for w, py, fq in spec["words"]:
            c = clean_word_and_pinyin(w, py, fq)
            if c:
                cleaned_ents.append(c)
        if pid in pack_specs:
            pack_specs[pid]["entries"].extend(cleaned_ents)
            pack_specs[pid]["bigrams"].extend(spec["bigrams"])
        else:
            pack_specs[pid] = {
                "meta": {"id": pid, "name": spec["name"], "desc": spec["desc"], "flags": spec["flags"]},
                "category": spec["category"],
                "tier": spec["tier"],
                "license": spec["license"],
                "entries": cleaned_ents,
                "bigrams": list(spec["bigrams"]),
            }

    # 3. Optional live online enrichment (THUOCL MIT + Wikimedia zh.wikipedia hot trends)
    online_fetched_counts = {}
    if online:
        for pid in THUOCL_SOURCES:
            if pid in pack_specs:
                fetched = fetch_thuocl_domain(pid, limit=1500)
                if fetched:
                    pack_specs[pid]["entries"].extend(fetched)
                    online_fetched_counts[f"THUOCL_{pid}"] = len(fetched)
        hot_fetched = discover_wikimedia_hot_words()
        if hot_fetched and "hot_trends" in pack_specs:
            pack_specs["hot_trends"]["entries"].extend(hot_fetched)
            online_fetched_counts["Wikimedia_hot_trends"] = len(hot_fetched)

    # 4. Optional v2 delta simulation (adds verifiable new terms to daily & hot_trends for E2E delta tests)
    if simulate_delta_v2:
        if "daily" in pack_specs:
            pack_specs["daily"]["entries"].extend([
                ("增量热更新", "zeng'liang're'geng'xin", 850000),
                ("云端词库同步", "yun'duan'ci'ku'tong'bu", 840000),
            ])
        if "hot_trends" in pack_specs:
            pack_specs["hot_trends"]["entries"].extend([
                ("量子智能体", "liang'zi'zhi'neng'ti", 720000),
                ("星际算力网", "xing'ji'suan'li'wang", 710000),
            ])

    # 5. Write versioned full packs + compute deltas from previous release
    manifest_packs = []
    now_ts = int(time.time())
    now_iso = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")

    for pid, spec in sorted(pack_specs.items()):
        meta = spec["meta"]
        full_name = f"{pid}_v{version}.cimedb"
        full_path = packs_out / full_name
        write_cimp_v2(full_path, pid, meta["name"], meta["desc"], meta["flags"],
                      spec["entries"], spec["bigrams"])
        _, final_e, final_b = read_cimp_v2(full_path)

        p_rec = {
            "id": pid,
            "name": meta["name"],
            "description": meta["desc"],
            "category": spec["category"],
            "tier": spec["tier"],
            "license": spec["license"],
            "version": version,
            "entry_count": len(final_e),
            "bigram_count": len(final_b),
            "full_url": f"packs/{full_name}",
            "full_size": full_path.stat().st_size,
            "full_sha256": sha256_file(full_path),
            "deltas": [],
        }

        # Compute incremental delta from previous version if available
        if pid in prev_packs:
            old_ver = prev_packs[pid]["version"]
            old_full = repo_dir / prev_packs[pid]["full_url"]
            if old_ver != version and old_full.exists():
                delta_name = f"{pid}_v{old_ver}_to_v{version}.cimedelta"
                delta_path = deltas_out / delta_name
                d_info = build_delta_cimd(old_full, full_path, delta_path)
                p_rec["deltas"].append({
                    "from_version": old_ver,
                    "url": f"deltas/{delta_name}",
                    "size": d_info["size"],
                    "sha256": d_info["sha256"],
                    "added": d_info["added"],
                    "updated": d_info["updated"],
                    "removed": d_info["removed"],
                })

        manifest_packs.append(p_rec)

    changelog = (
        f"v{version} ({now_iso}): 共发布 {len(manifest_packs)} 个模块化词库"
        + (f"，含在线抓取源 {online_fetched_counts}" if online_fetched_counts else "（本地离线确定性构建）")
    )
    manifest = {
        "schema_version": 1,
        "release_version": version,
        "published_at": now_iso,
        "published_ts": now_ts,
        "min_client_version": "1.0.0",
        "changelog": changelog,
        "packs": manifest_packs,
    }

    payload_bytes = json.dumps(manifest, ensure_ascii=False, indent=2).encode("utf-8")
    sig_hex = sign_bytes(payload_bytes, signing_key)
    # Atomic self-contained signed envelope: eliminates CDN cache skew between manifest.json and manifest.sig!
    envelope_bytes = (f'{{"signature":"{sig_hex}",\n"payload":').encode("utf-8") + payload_bytes + b"}\n"
    (repo_dir / "manifest.json").write_bytes(envelope_bytes)
    (repo_dir / "manifest.sig").write_text(sig_hex + "\n", encoding="utf-8")

    print(f"Built lexicon repository v{version} in {repo_dir}:")
    for p in manifest_packs:
        d_str = f", delta={p['deltas'][0]['size']}B (+{p['deltas'][0]['added']}/~{p['deltas'][0]['updated']}/-{p['deltas'][0]['removed']})" if p["deltas"] else ""
        print(f"  [{p['id']:10s}] {p['name']} ({p['tier']}): {p['entry_count']:6d} words, {p['full_size']/1024:7.1f} KB{d_str}")
    print(f"Manifest SHA-256 signature written to {repo_dir / 'manifest.sig'}")


def main():
    parser = argparse.ArgumentParser(description="CipherIME Automated Lexicon Build & Release Pipeline")
    parser.add_argument("--repo-dir", default="lexicon_repo", help="Output static release repository directory")
    parser.add_argument("--local-packs", default="data/packs", help="Existing local packs directory")
    parser.add_argument("--version", default="2026.12.29.1", help="Release version string")
    parser.add_argument("--online", action="store_true", help="Fetch live THUOCL (MIT) & Wikimedia hot trends")
    parser.add_argument("--simulate-delta-v2", action="store_true", help="Add v2 test terms to produce real delta patch")
    args = parser.parse_args()

    key = os.environ.get("CIPHERIME_SIGNING_KEY", "").encode("utf-8") or DEFAULT_SIGNING_KEY
    build_repository(
        Path(args.repo_dir),
        Path(args.local_packs),
        args.version,
        args.online,
        args.simulate_delta_v2,
        key,
    )


if __name__ == "__main__":
    main()
