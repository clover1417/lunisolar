#[derive(Clone, Copy, PartialEq)]
enum Script {
    Latin,
    Greek,
    Cyrillic,
}

const TWINS: &str = "AΑА BΒВ CС EΕЕ HΗН IΙІ JЈ KΚК MΜМ NΝ OΟО PΡР SЅ TΤТ XΧХ YΥУ ZΖ \
                     aαа cс eе hһ iιі jј kκк mм nηп oοо pρр rг sѕ tτт uυ vν xχх yу wω";

fn script(c: char) -> Option<Script> {
    match c {
        '\u{370}'..='\u{3ff}' | '\u{1f00}'..='\u{1fff}' => Some(Script::Greek),
        '\u{400}'..='\u{52f}' => Some(Script::Cyrillic),
        _ if c.is_alphabetic() && c < '\u{250}' => Some(Script::Latin),
        '\u{1e00}'..='\u{1eff}' => Some(Script::Latin),
        _ => None,
    }
}

fn twin(c: char, wanted: Script) -> Option<char> {
    if script(c).is_none_or(|s| s == wanted) {
        return Some(c);
    }
    TWINS
        .split_whitespace()
        .find(|shape| shape.contains(c))?
        .chars()
        .find(|&other| script(other) == Some(wanted))
}

pub(crate) fn settle<'a>(words: impl Iterator<Item = &'a mut String>) {
    let mut words: Vec<_> = words.collect();
    let mut counts = [0; 3];
    for c in words.iter().flat_map(|w| w.chars()) {
        if let Some(s) = script(c) {
            counts[s as usize] += 1;
        }
    }
    // One letter alone says nothing about its script, and a round one is a zero in practice.
    if let [word] = words.as_mut_slice()
        && word.chars().count() == 1
        && let Some(c) = word.chars().next().and_then(|c| twin(c, Script::Latin))
    {
        **word = if c == 'O' { '0' } else { c }.to_string();
        return;
    }
    let line = [Script::Latin, Script::Greek, Script::Cyrillic]
        .into_iter()
        .rev()
        .max_by_key(|&s| counts[s as usize])
        .unwrap_or(Script::Latin);
    for word in &mut words {
        let scripts: Vec<_> = word.chars().filter_map(script).collect();
        if scripts.iter().all(|&s| s == line) {
            continue;
        }
        let whole: Option<String> = word.chars().map(|c| twin(c, line)).collect();
        if let Some(text) = whole {
            **word = text;
        } else if scripts.iter().filter(|&&s| s == line).count() * 2 > scripts.len() {
            **word = word.chars().map(|c| twin(c, line).unwrap_or(c)).collect();
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn settled(line: &str) -> String {
        let mut words: Vec<String> = line.split(' ').map(Into::into).collect();
        settle(words.iter_mut());
        words.join(" ")
    }

    #[test]
    fn line_script_decides() {
        assert_eq!(
            settled("Thin wires outperform сорреr"),
            "Thin wires outperform copper"
        );
        assert_eq!(settled("ν4.18.2 released"), "v4.18.2 released");
        assert_eq!(settled("Open файл now please"), "Open файл now please");
        assert_eq!(settled("Привет Mосква"), "Привет Москва");
        assert_eq!(settled("Hà Nội là thủ đô"), "Hà Nội là thủ đô");
    }

    #[test]
    fn a_letter_alone_is_latin_and_a_ring_is_zero() {
        assert_eq!(settled("Ο"), "0");
        assert_eq!(settled("Α"), "A");
        assert_eq!(settled("Я"), "Я");
    }
}
