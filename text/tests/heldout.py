"""Evaluate one OCR model across seven groups and ten Latin-only renderings."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

from smoke import edit_distance, fixture

LABELS = {
    "english": """Captured yesterday at noon
Marble columns on the terrace
Your parcel is on the way.
Musicians gather at dawn
Across the highway at sunset
Observatory closes at 6 PM
The seed vault is kept cool.
Birds migrate in September.
A minute before departure
Is there a pharmacy nearby?
Starlight over the mountains
Book your seat by the aisle.
I brought a pair of mittens.
Follow the trail to the pier.
The frogs sing after rain.
Six recipes for winter soup""",
    "vietnamese": """Đèn đường vừa bật sáng
Giá vé khứ hồi
Sử dụng năng lượng sạch
Nghệ sĩ trình diễn trên sân khấu
Phía sau cánh rừng
Lời nhắn từ người bạn cũ
Tàu hỏa sắp tới ga
Mùa xuân trên đảo nhỏ
Chuyến bay đã hạ cánh
Buổi chiều đầy nắng
Lá vàng bên hồ nước
Hưởng ứng ngày hội sách
Cánh cửa vẫn mở
Chiếc nón của bà
Tối nay trời nhiều mây
Đồng cỏ xanh mướt""",
    "other_latin": """Les étoiles du matin
La lumière du château
Il était une fois
¿Dónde está mi equipaje?
La niña toca la guitarra
Brot und süße Äpfel
Mercoledì di festa
Dois corações unidos
Błękitne niebo nad łąką
Śpiew ptaków o świcie
Små båtar vid hamnen
Høje træer i skoven
Fågeln är på väg
Yeşil çay ve kahve
Kışın yağan kar
Åsen ligger mot øst""",
    "greek": """Τα μικρά παιδιά γελούν
Το θέατρο ανοίγει στις έξι
Πού είναι ο σταθμός;
Η θάλασσα είναι γαλάζια
Καφές στην αυλή
Ήλιος και σύννεφα
Άφησε ένα μήνυμα
Βόλτα στο δάσος
Σταθμός του μετρό
Η πόρτα έκλεισε
Ζήτησα ένα εισιτήριο
Φτάνουμε την Κυριακή
Όλα τα σχέδια μαζί
Ποδήλατα στην πλατεία
Είδαμε το ηλιοβασίλεμα
Αύξηση τιμών 12%""",
    "russian": """На кухне кипит вода
Рейс задержан до 18:45
Письмо пришло вчера
Тихий сад за домом
Во дворе играют дети
Ранний поезд на север
Сколько стоит билет?
Спектакль окончен
Здесь растут берёзы
Он забыл свой телефон
Горячий кофе и хлеб
Цифровая подпись
Солнце скрылось за горой
Прогноз на выходные
Кафе в центре города
Утром мы едем за город""",
    "ukrainian": """Сьогодні чудова погода
Гора за нашим будинком
Квітневий дощ у місті
Ми йдемо до школи
Поїзд вже прибув
Майстерня біля річки
Свіжі фрукти на столі
Час для відпочинку
Ранкове сонце на даху
Дякую за запрошення
У вікні горить світло
Ця книжка дуже цікава
Політ до Львова
Зателефонуйте ввечері
Вартість поїздки 450 грн
Новини цього тижня""",
    "mixed": """Station / Станция
Події цього тижня (Events)
Αθήνα to Rome
Билет : 5 / Ticket 5
Edit: Επεξεργασία
Package: δοκιμή
Листопад 2026 - Release
Σήμα WiFi στο σπίτι
Đồng hồ / Часы / Ρολόι
Список задач: Task 9
Σάββατο / Субота
Формат PDF за замовчуванням
Overview: Огляд і коментарі
Settings: Ήχος και φως
Song title: Μικρή πόλη
Портрет сім'ї / Family photo""",
}

MULTISCRIPT = (("Noto Sans", 16), ("DejaVu Sans", 24), ("Liberation Mono", 18), ("Carlito", 22))
LATIN = tuple((font, size) for font in (
    "Cantarell", "Noto Serif", "Liberation Sans", "Adwaita Sans", "DejaVu Serif"
) for size in (16, 23))


def evaluate(binary, model, path, fonts, groups):
    for font in sorted({name for name, _ in fonts}):
        actual = subprocess.check_output(["fc-match", "-f", "%{family}", font], text=True)
        if font not in actual.split(","):
            raise RuntimeError(f"Missing font: {font}")
    result = {}
    for name in groups:
        expected = LABELS[name]
        lines = expected.splitlines()
        errors = count = exact = total = 0
        for font, size in fonts:
            fixture(path, lines, size, dark=size == 16, font=font)
            command = [binary, path]
            if model:
                command.extend(["--model", model])
            actual = subprocess.check_output(command, text=True, timeout=30).strip()
            errors += edit_distance(expected, actual)
            count += len(expected)
            exact += sum(a == b for a, b in zip(lines, actual.splitlines()))
            total += len(lines)
        result[name] = [errors, count, exact, total]
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--model", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="lunar-eval-") as tmp:
        os.environ["XDG_DATA_HOME"] = tmp
        image = Path(tmp) / "page.png"
        output = {
            "multiscript": evaluate(args.binary, args.model, image, MULTISCRIPT, LABELS),
            "latin10": evaluate(args.binary, args.model, image, LATIN,
                                ("english", "vietnamese", "other_latin")),
        }
        print(json.dumps(output, ensure_ascii=False, indent=2))
