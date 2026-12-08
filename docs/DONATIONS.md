# Донаты

Программа **бесплатная** (MIT). Донат — по желанию, отдельной «платной версии» нет.

## GitHub Sponsors

**Не подключаем** (мастер на github.com/sponsors можно закрыть и не отправлять на проверку). Для РФ выплаты на свой банк через Sponsors недоступны; fiscal host — только через отдельную организацию и заявку.

В репозитории **нет** `github:` в [.github/FUNDING.yml](../.github/FUNDING.yml) — на GitHub не висит кнопка Sponsor.

---

## Telegram Wallet — TON (крипта)

**Wallet** в Telegram: [@wallet](https://t.me/wallet) (раньше «Кошелёк»).

### Адрес для пополнения (NotNow Shell)

Сеть **TON**. Скопируйте адрес или отсканируйте QR:

```
UQAZz8LHnhRF8pEyukitRp_CpqwxqkweHsrfkYCTZg2h-hK7
```

![QR для перевода TON в Wallet](assets/ton-wallet-qr.png)

**Как отправить донат:** Telegram → **Wallet** → **Отправить** → вставьте адрес выше (или откройте QR камерой в Wallet). Сумма любая, необязательно.

⚠️ Проверяйте адрес по первым и последним символам. **Сид-фразу** (secret words) никому не пишите.

### Текст для закрепа в [t.me/notnowshell](https://t.me/notnowshell)

Можно вставить как есть (и приложить картинку `docs/assets/ton-wallet-qr.png` или скрин из Wallet):

```text
Поддержать NotNow Shell — необязательно, программа бесплатная (MIT).

TON (Telegram Wallet → Отправить):
UQAZz8LHnhRF8pEyukitRp_CpqwxqkweHsrfkYCTZg2h-hK7

Или отсканируйте QR в закрепе.
Спасибо!
```

### Что поставить в программе (`buyUrl`)

Кнопка *Поддержать NotNow Shell* открывает **одну ссылку в браузере**. У Wallet нет такой же простой веб-ссылки, как у Ko-fi.

| `buyUrl` | Зачем |
|----------|--------|
| `https://t.me/notnowshell` | Пользователь попадает в канал и читает закреп с Wallet |
| `https://ko-fi.com/notcodeio` | Донат картой / PayPal (если заведёте Ko-fi) |

Пример в `config/notnow.example.ini` — канал + инструкция в закрепе.

---

## Ko-fi (по желанию, не крипта)

[ko-fi.com](https://ko-fi.com) — страница «купить кофе» для карты/PayPal. Ссылка уже в `FUNDING.yml`; страницу нужно создать на сайте.

---

## Где это видно

| Место | Настройка |
|--------|-----------|
| Кнопки рядом с репо на GitHub | только `custom:` в FUNDING.yml (Telegram, Ko-fi) |
| README | ссылки на канал и Ko-fi |
| NotNow Shell | `[general] buyUrl` в `notnow.ini` |

После смены `buyUrl`: `NotNow.exe --reload` или перезапуск оболочки.