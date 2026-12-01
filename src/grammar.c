/*
 * Gramática aproximada de las palabras del diccionario de OpenGlyph, que no
 * dice qué clase de palabra es cada entrada:
 *
 *   - VERBO: la traducción (casi siempre en inglés, al estilo de Faulkner)
 *     empieza por un verbo: «hear», «give, put», «be strong», «(to) hide»...
 *     Para las palabras que en inglés son a la vez nombre y verbo («work»,
 *     «praise», «fear») decide el determinativo final de la grafía egipcia:
 *     piernas (D54), brazo con palo (D40), hombre con la mano en la boca (A2),
 *     etc. indican verbo; persona, plural, casa o país extranjero, nombre.
 *
 *   - INICIO DE FRASE: palabras que abren una oración o una proposición en
 *     egipcio medio: iw, isT, mk, ix, kA, xr, ir «en cuanto a, si», las
 *     negaciones nn y bn, los pronombres independientes ink, ntk, ntf, nts,
 *     xft «cuando», HAt-sp «año de reinado», HA «ojalá».
 *
 * Es una aproximación para orientarse, no un análisis gramatical.
 */
#include "hieroocr.h"

#include <ctype.h>
#include <string.h>
#include <strings.h>

/* Verbos ingleses frecuentes en las traducciones (forma base). */
static const char *VERBS[] = {
    "abandon", "abhor", "abide", "accept", "accompany", "accomplish", "accumulate", "accuse", "achieve", "acclaim",
    "act", "add", "adore", "adorn", "advance", "afflict", "agree", "alight", "allot", "allow", "anoint", "answer",
    "appear", "appease", "appoint", "approach", "arise", "arm", "arrange", "arrest", "arrive", "ascend", "ask",
    "assemble", "assign", "associate", "attack", "attain", "attend", "avoid", "await", "awake", "bake", "bandage",
    "bathe", "bear", "beat", "become", "beg", "beget", "begin", "behold", "believe", "belong", "bend", "beseech",
    "besiege", "bind", "bite", "blanch", "bless", "blind", "block", "bloom", "blow", "boast", "boil", "bore",
    "borrow", "break", "breathe", "brew", "bring", "build", "burn", "burst", "bury", "buy", "call", "carry",
    "carve", "cast", "catch", "cause", "cease", "celebrate", "cense", "chase", "chew", "choose", "cleanse",
    "clear", "cleave", "climb", "cling", "close", "clothe", "collect", "come", "command", "commit", "compel",
    "complain", "complete", "conceal", "conceive", "condemn", "confirm", "conquer", "consider", "construct",
    "consume", "contend", "continue", "convey", "cook", "cool", "copulate", "count", "cover", "crawl", "create",
    "creep", "cross", "crush", "cry", "cultivate", "curse", "cut", "damage", "dance", "dare", "decay", "deceive",
    "decide", "decorate", "decree", "dedicate", "defeat", "defend", "delay", "deliver", "demand", "deny",
    "depart", "deprive", "descend", "desire", "destroy", "detain", "devour", "die", "dig", "diminish", "dip",
    "direct", "disappear", "discover", "dispatch", "dispel", "display", "dispute", "dissolve", "distinguish",
    "distribute", "disturb", "divide", "do", "drag", "draw", "dread", "dream", "dress", "drink", "drip", "drive",
    "drown", "dwell", "eat", "embalm", "embrace", "employ", "empty", "encircle", "enclose", "encounter", "end",
    "endow", "endure", "enjoy", "enlarge", "enrich", "enter", "entrust", "equip", "escape", "establish", "exalt",
    "examine", "exceed", "excel", "exist", "expel", "extend", "extol", "fail", "fall", "fashion", "fasten",
    "fatten", "fear", "feed", "feel", "fell", "fetch", "fetter", "fight", "fill", "find", "finish", "flee",
    "float", "flood", "flourish", "flow", "fly", "fold", "follow", "forget", "forgive", "form", "found", "free",
    "freshen", "frighten", "gather", "give", "glitter", "go", "govern", "grant", "grasp", "greet", "grieve",
    "grind", "grow", "guard", "guide", "hack", "hand", "hang", "happen", "harm", "harness", "hasten", "hate",
    "have", "heal", "hear", "heat", "help", "hew", "hide", "hinder", "hit", "hold", "honour", "hurry", "hunt",
    "illumine", "impose", "impoverish", "inform", "inherit", "injure", "inspect", "install", "instruct",
    "intend", "inundate", "invoke", "join", "journey", "judge", "jump", "keep", "kill", "kiss", "knead", "kneel",
    "knot", "know", "lack", "lament", "land", "last", "laugh", "lay", "lead", "leap", "learn", "leave", "lend",
    "lie", "lift", "light", "like", "linger", "listen", "live", "load", "lock", "look", "loose", "loosen", "lose",
    "love", "make", "manifest", "march", "mark", "marry", "measure", "meet", "mend", "milk", "mingle", "mix",
    "moor", "mount", "mourn", "move", "multiply", "murmur", "navigate", "need", "neglect", "nourish", "nurse",
    "obey", "observe", "obtain", "occupy", "offer", "open", "oppose", "oppress", "ordain", "order", "overflow",
    "overlay", "overthrow", "overturn", "overwhelm", "own", "paint", "pass", "pay", "penetrate", "perceive",
    "perform", "perish", "permit", "persist", "pierce", "place", "plaster", "play", "plead", "please", "plough",
    "plunder", "pluck", "plunge", "point", "pound", "pour", "praise", "pray", "precede", "prepare", "present",
    "preserve", "press", "prevail", "prevent", "proceed", "proclaim", "produce", "promote", "pronounce",
    "propitiate", "prosper", "protect", "provide", "pull", "punish", "purify", "purge", "pursue", "push", "put",
    "quarrel", "quench", "raise", "rage", "rave", "reach", "read", "reap", "rebel", "receive", "reckon",
    "recognize", "recite", "recount", "refresh", "refuse", "register", "rejoice", "rejuvenate", "relate",
    "release", "remain", "remember", "remove", "renew", "repay", "repeat", "repel", "replace", "reply",
    "report", "repulse", "rescue", "resist", "respect", "rest", "restore", "restrain", "retreat", "return",
    "reveal", "revere", "reward", "rise", "roast", "rob", "roll", "rot", "row", "rub", "ruin", "rule", "run",
    "sacrifice", "sail", "satisfy", "save", "say", "scatter", "scorch", "scrape", "search", "see", "seek",
    "seize", "select", "sell", "send", "separate", "serve", "set", "settle", "sever", "sew", "shake", "shape",
    "share", "sharpen", "shave", "shine", "shoot", "shout", "show", "shut", "sing", "sink", "sit", "slaughter",
    "slay", "sleep", "slide", "smash", "smear", "smell", "smite", "sniff", "sow", "speak", "spend", "spill",
    "spin", "spit", "split", "spoil", "spread", "spring", "sprinkle", "squeeze", "stand", "stare", "start",
    "stay", "steal", "steer", "step", "stick", "sting", "stink", "stir", "stop", "store", "strengthen",
    "stretch", "strew", "stride", "strike", "string", "strip", "strive", "stumble", "subdue", "submerge",
    "succeed", "suck", "suckle", "suffer", "summon", "supply", "support", "suppress", "surge", "surround",
    "survive", "swallow", "sweat", "sweep", "swell", "swim", "swear", "take", "talk", "tame", "taste", "teach",
    "tear", "tell", "tend", "terrify", "test", "thank", "think", "thirst", "throw", "thrust", "tie", "tire",
    "toil", "touch", "trample", "transfer", "transport", "trap", "travel", "traverse", "tread", "tremble",
    "trust", "turn", "unite", "uncover", "undertake", "unload", "unloose", "uplift", "use", "utter", "vanquish",
    "vex", "vindicate", "visit", "vomit", "wade", "wail", "wait", "wake", "walk", "wander", "want", "wash",
    "watch", "water", "weaken", "weave", "weep", "weigh", "wish", "withdraw", "withhold", "wipe", "work",
    "worship", "wound", "wrap", "wring", "write", "yearn", "yield", NULL};

/* Verbos que en inglés también son nombres: decide la grafía egipcia. */
static const char *AMBIG[] = {
    "act", "answer", "attack", "bandage", "bear", "bend", "blow", "boast", "brew", "burn", "call", "cast",
    "catch", "command", "control", "cook", "cover", "cry", "cut", "damage", "dance", "decay", "decree",
    "delay", "desire", "display", "dispute", "dream", "dress", "drink", "end", "escape", "fall", "fear",
    "fight", "flood", "flow", "fold", "form", "found", "guard", "guide", "hand", "harm", "heat", "help",
    "hunt", "journey", "judge", "kiss", "lack", "land", "last", "lead", "leap", "light", "load", "lock",
    "look", "love", "march", "mark", "measure", "milk", "nurse", "offer", "order", "pass", "pay", "place",
    "plaster", "play", "plunder", "point", "praise", "present", "purge", "rage", "reach", "rebel", "record",
    "register", "report", "rest", "return", "reward", "rise", "roll", "row", "ruin", "rule", "run", "sail",
    "seal", "set", "shape", "share", "shout", "show", "sleep", "slaughter", "smell", "spin", "spring", "stand",
    "stare", "start", "step", "stick", "store", "strike", "string", "strip", "support", "surge", "swallow",
    "sweat", "taste", "tear", "test", "thirst", "touch", "trap", "tread", "turn", "use", "wait", "wake",
    "walk", "watch", "water", "wish", "work", "worship", "wound", NULL};

/* Determinativos que suelen cerrar verbos, y los que suelen cerrar nombres. */
static const char *VERB_DET[] = {"D54", "D55", "D56", "D40", "D41", "D44", "A24", "A2", "A7", "A9", "A28",
                                 "A30", "A5", "A16", "A17", "G37", "D3", "D6", "D9", "D10", "F51", "Y1", NULL};
static const char *NOUN_DET[] = {"A1", "B1", "A40", "A50", "B7", "Z2", "Z3", "Z1", "O1", "O49", "N23", "N25",
                                 "N33", "T14", "U33", "W22", "W24", "M2", "M3", "Q7", "I9", "N5", NULL};

/* Palabras que abren frase: prefijos de su traducción en el diccionario. */
static const char *START_GLOSS[] = {
    "non-eclitic particle", "non-enclitic particle", "(non - partícula enclítica)", "non-partícula enclítica",
    "behold", "is, are", "then, therefore", "so, then", "negative particle", "old negative particle",
    "as to, if", "i am", "you, belongs to you", "he, belongs to him", "regnal year", "would that",
    "and, further", "when, according to", NULL};
/* ... y traducciones que tienen que ser exactamente eso */
static const char *START_EXACT[] = {"not", "she", "not, there is not", NULL};

static int in_list(const char *w, const char **list)
{
    for (int i = 0; list[i]; i++)
        if (strcmp(w, list[i]) == 0)
            return 1;
    return 0;
}

int grammar_category(const DictEntry *e)
{
    if (!e || e->is_sign || e->n < 1)
        return GRAM_OTHER;
    char g[256];
    snprintf(g, sizeof g, "%s", e->trad ? e->trad : "");
    for (char *c = g; *c; c++)
        *c = (char)tolower((unsigned char)*c);
    for (int i = 0; START_GLOSS[i]; i++)
        if (strncmp(g, START_GLOSS[i], strlen(START_GLOSS[i])) == 0)
            return GRAM_START;
    char first[128];
    size_t k = strcspn(g, ",;");
    if (k >= sizeof first)
        k = sizeof first - 1;
    memcpy(first, g, k);
    first[k] = 0;
    while (k > 0 && (first[k - 1] == ' ' || first[k - 1] == '?' || first[k - 1] == '!'))
        first[--k] = 0;
    {   /* traducción completa (sin las interrogaciones finales) */
        char whole[256];
        snprintf(whole, sizeof whole, "%s", g);
        size_t m = strlen(whole);
        while (m > 0 && strchr(" ?!.", whole[m - 1]))
            whole[--m] = 0;
        if (in_list(whole, START_EXACT))
            return GRAM_START;
    }

    const char *f = first;
    while (*f == ' ')
        f++;
    if (strncmp(f, "(to)", 4) == 0 || strncmp(f, "to ", 3) == 0 || strncmp(f, "be ", 3) == 0 ||
        strcmp(f, "be") == 0 || strncmp(f, "become ", 7) == 0)
        return GRAM_VERB;
    char w[64];
    int n = 0;
    while (f[n] && isalpha((unsigned char)f[n]) && n < (int)sizeof w - 1) {
        w[n] = f[n];
        n++;
    }
    w[n] = 0;
    if (n == 0)
        return GRAM_OTHER;
    /* «make firm», «go out»: verbo + complemento sigue siendo verbo; «great house» no */
    if (!in_list(w, VERBS))
        return GRAM_OTHER;
    if (!in_list(w, AMBIG))
        return GRAM_VERB;
    /* nombre o verbo: el último signo de la grafía */
    const char *last = sign_code(e->s[e->n - 1]);
    if (in_list(last, VERB_DET))
        return GRAM_VERB;
    if (in_list(last, NOUN_DET))
        return GRAM_OTHER;
    /* «a/the X» delante, o un plural, es nombre; si no, se queda como verbo si la
     * segunda acepción también empieza por un verbo */
    const char *rest = g + strlen(first);
    while (*rest == ',' || *rest == ';' || *rest == ' ')
        rest++;
    n = 0;
    while (rest[n] && isalpha((unsigned char)rest[n]) && n < (int)sizeof w - 1) {
        w[n] = rest[n];
        n++;
    }
    w[n] = 0;
    return n && in_list(w, VERBS) && !in_list(w, AMBIG) ? GRAM_VERB : GRAM_OTHER;
}
