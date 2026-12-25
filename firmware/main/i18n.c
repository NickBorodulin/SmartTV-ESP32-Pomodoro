#include "i18n.h"
#include "settings.h"

/* One row per language; columns are i18n_id_t. Keep every row identical
 * in size (7 * I18N_COUNT). Screen strings are intentionally short to fit
 * the 240 px wide, 8x8 font. */
static const char *const STR[I18N_LANG_COUNT][I18N_COUNT] = {
    [I18N_EN] = {
        "FOCUS - ", "BREAK", "LONG BREAK", "PAUSED",
        "ends", "TODAY", "H", "L", "waiting for time...", "OTA ready",
        "connecting...", "tap: goal/hum  hold: screens", "tap: pause  hold: setup",
        "tap: resume  hold: setup", "WiFi setup", "pass",
        "READING", "STUDYING", "CODING", "TASKS", "DRAWING",
        "CLEAR", "PARTLY", "CLOUDY", "FOG", "DRIZZLE", "RAIN", "SNOW",
        "THUNDER", "WEATHER", " RAIN", "HUMIDITY",
        "CLOCK", "FOCUS", "MINI", "WEATHER", "SETTINGS", "READY", "NO MINI APPS",
        "SCREENS", "tap: next  hold: select",
    },
    [I18N_RU] = {
        "ФОКУС - ", "ПЕРЕРЫВ", "ДЛИННАЯ ПАУЗА",
        "ПАУЗА", "до", "СЕГОДНЯ", "В", "Н",
        "ожидание времени...", "OTA готово", "подключение...",
        "тап: цель/вл.  удерж: экраны", "тап: пауза  удерж: сеть",
        "тап: пуск  удерж: сеть", "Настройка WiFi", "пароль",
        "ЧТЕНИЕ", "УЧЁБА", "КОДИНГ", "ЗАДАЧИ", "РИСОВАНИЕ",
        "ЯСНО", "ПЕРЕМЕННО", "ОБЛАЧНО", "ТУМАН", "МОРОСЬ", "ДОЖДЬ",
        "СНЕГ", "ГРОЗА", "ПОГОДА", " ДОЖДЬ", "ВЛАЖНОСТЬ",
        "ЧАСЫ", "ФОКУС", "МИНИ", "ПОГОДА", "НАСТРОЙКИ", "ГОТОВ", "НЕТ МИНИ-ПРИЛОЖЕНИЙ",
        "ЭКРАНЫ", "тап: далее  удерж: выбрать",
    },
    [I18N_DE] = {
        "FOKUS - ", "PAUSE", "LANGE PAUSE", "PAUSE",
        "endet", "HEUTE", "H", "T", "warte auf Zeit...", "OTA bereit",
        "verbinde...", "tippen: Ziel/Feuchte  halten: Menü",
        "tippen: Pause  halten: Setup", "tippen: weiter  halten: Setup",
        "WiFi-Einrichtung", "Passwort",
        "LESEN", "LERNEN", "CODIEREN", "AUFGABEN", "ZEICHNEN",
        "KLAR", "WECHSELND", "BEWÖLKT", "NEBEL", "NIESEL", "REGEN",
        "SCHNEE", "GEWITTER", "WETTER", " REGEN", "FEUCHTE",
        "UHR", "FOKUS", "MINI", "WETTER", "OPTIONEN", "BEREIT", "KEINE MINI-APPS",
        "BILDSCHIRME", "tippen: weiter  halten: wählen",
    },
    [I18N_FR] = {
        "FOCUS - ", "PAUSE", "PAUSE LONGUE",
        "PAUSE", "fin", "AUJOURD'HUI", "H", "B",
        "attente de l'heure...", "OTA prêt", "connexion...",
        "toucher: objectif/hum.  tenir: écrans", "toucher: pause  tenir: menu",
        "toucher: reprise  tenir: menu", "Configurer WiFi", "mot de passe",
        "LECTURE", "ÉTUDES", "CODE", "TÂCHES", "DESSIN",
        "DÉGAGÉ", "PARTIEL", "NUAGEUX", "BROUILLARD", "BRUINE", "PLUIE",
        "NEIGE", "ORAGE", "MÉTÉO", " PLUIE", "HUMIDITÉ",
        "HORLOGE", "FOCUS", "MINI", "MÉTÉO", "RÉGLAGES", "PRÊT", "AUCUNE MINI-APP",
        "ÉCRANS", "toucher: suivant  tenir: choisir",
    },
    [I18N_PT] = {
        "FOCO - ", "PAUSA", "PAUSA LONGA", "PAUSA",
        "termina", "HOJE", "M", "m", "aguardando hora...", "OTA pronto",
        "conectando...", "toque: meta/úmido  segure: telas",
        "toque: pausa  segure: menu", "toque: voltar  segure: menu",
        "Configurar WiFi", "senha",
        "LEITURA", "ESTUDO", "CÓDIGO", "TAREFAS", "DESENHO",
        "LIMPO", "PARCIAL", "NUBLADO", "NEVOEIRO", "GAROA", "CHUVA",
        "NEVE", "TROVÃO", "CLIMA", " CHUVA", "UMIDADE",
        "RELÓGIO", "FOCO", "MINI", "CLIMA", "OPÇÕES", "PRONTO", "SEM MINI-APPS",
        "ECRÃS", "toque: próximo  segure: escolher",
    },
    [I18N_ES] = {
        "FOCO - ", "PAUSA", "PAUSA LARGA", "PAUSA",
        "termina", "HOY", "M", "m", "esperando la hora...", "OTA listo",
        "conectando...", "toca: meta/hum.  pulsa: pantallas",
        "toca: pausa  pulsa: menú", "toca: seguir  pulsa: menú",
        "Configurar WiFi", "clave",
        "LECTURA", "ESTUDIO", "CÓDIGO", "TAREAS", "DIBUJO",
        "DESPEJADO", "PARCIAL", "NUBLADO", "NIEBLA", "LLOVIZNA", "LLUVIA",
        "NIEVE", "TORMENTA", "TIEMPO", " LLUVIA", "HUMEDAD",
        "RELOJ", "ENFOQUE", "MINI", "TIEMPO", "AJUSTES", "LISTO", "SIN MINI-APPS",
        "PANTALLAS", "toca: siguiente  pulsa: elegir",
    },
    [I18N_IT] = {
        "FUOCO - ", "PAUSA", "PAUSA LUNGA", "PAUSA",
        "fine", "OGGI", "M", "m", "attesa dell'ora...", "OTA pronto",
        "connessione...", "tocca: obiettivo/umid.  tieni: schermi",
        "tocca: pausa  tieni: menu", "tocca: riprendi  tieni: menu",
        "Configura WiFi", "password",
        "LETTURA", "STUDIO", "CODICE", "COMPITI", "DISEGNO",
        "SERENO", "PARZIALE", "NUVOLOSO", "NEBBIA", "PIOGGINA", "PIOGGIA",
        "NEVE", "TEMPORALE", "METEO", " PIOGGIA", "UMIDITÀ",
        "OROLOGIO", "FUOCO", "MINI", "METEO", "OPZIONI", "PRONTO", "NESSUNA MINI-APP",
        "SCHERMI", "tocca: avanti  tieni: scegli",
    },
};

const char *i18n_get(i18n_id_t id)
{
    unsigned lang = g_settings.language;
    if (lang >= I18N_LANG_COUNT) lang = I18N_RU;
    if ((int)id < 0 || id >= I18N_COUNT) return "";
    return STR[lang][id] ? STR[lang][id] : STR[I18N_EN][id];
}

const char *i18n_language_name(unsigned lang)
{
    static const char *const NAMES[I18N_LANG_COUNT] = {
        "English", "Русский", "Deutsch", "Français", "Português", "Español", "Italiano",
    };
    return lang < I18N_LANG_COUNT ? NAMES[lang] : NAMES[I18N_EN];
}
