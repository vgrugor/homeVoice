// Скопіюйте у secrets.h (він у .gitignore) і впишіть свої значення.
#pragma once

#define WIFI_SSID       "назва-мережі"
#define WIFI_PASSWORD   "пароль"
#define GEMINI_API_KEY  "ключ з aistudio.google.com/apikey"

// Дім для Прогнозу погоди (Open-Meteo): широта й довгота рядками, як у URL, і назва місця.
// Без цих рядків береться центр Києва.
#define WEATHER_LAT     "50.45"
#define WEATHER_LON     "30.52"
#define WEATHER_PLACE   "Київ"
