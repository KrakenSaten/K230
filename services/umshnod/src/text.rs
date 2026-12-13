//! Remote text, and text a client asks to send (docs/api/mesh.md, "Remote
//! text"): the same rule meshcored applies, so a client reads both services'
//! text the same way.
//!
//! A name or a message body is chosen by whoever is on the air. Rust holds
//! it as well-formed UTF-8 already; what is left is the controls: C0 other
//! than newline and tab, DEL, and C1 become U+FFFD, so no escape sequence
//! survives into a terminal or a panel. Outbound text is refused instead.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

fn unwanted(c: char) -> bool {
    (c.is_control() && c != '\n' && c != '\t') || ('\u{80}'..='\u{9f}').contains(&c)
}

/// Remote text as this API emits it, cut on a character boundary to at
/// most `max` bytes.
pub fn remote(text: &str, max: usize) -> String {
    let mut out = String::with_capacity(text.len().min(max));
    for c in text.chars() {
        let c = if unwanted(c) { '\u{FFFD}' } else { c };
        if out.len() + c.len_utf8() > max {
            break;
        }
        out.push(c);
    }
    out
}

/// Why outbound text is refused, or `None` when it may be sent.
pub fn refuse_outbound(text: &str, limit: usize) -> Option<String> {
    if text.is_empty() {
        return Some("text is empty".into());
    }
    if text.len() > limit {
        return Some(format!("text is {} bytes; at most {limit}", text.len()));
    }
    if text.chars().any(unwanted) {
        return Some("text holds a control character".into());
    }
    if text.trim().is_empty() {
        return Some("text is only white space".into());
    }
    None
}

/// Why a node name is refused, or `None` when it may be used.
pub fn refuse_name(name: &str, max: usize) -> Option<String> {
    if name.is_empty() || name.len() > max {
        return Some(format!("a name is 1 to {max} bytes"));
    }
    if name.chars().any(|c| c.is_control() || unwanted(c)) {
        return Some("a name is one line with no control characters".into());
    }
    if name.trim().is_empty() {
        return Some("a name is not only spaces".into());
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn controls_are_replaced_and_scripts_kept() {
        assert_eq!(remote("Hei på deg\u{1b}[31m", 64), "Hei på deg\u{FFFD}[31m");
        assert_eq!(remote("a\nb\tc\u{85}", 64), "a\nb\tc\u{FFFD}");
        assert_eq!(remote("ÆØÅ👍", 64), "ÆØÅ👍");
    }

    #[test]
    fn remote_text_is_cut_on_a_character() {
        assert_eq!(remote("ab👍", 5), "ab");
        assert_eq!(remote("ab👍", 6), "ab👍");
    }

    #[test]
    fn outbound_text_is_refused_not_mended() {
        assert!(refuse_outbound("hello", 160).is_none());
        assert!(refuse_outbound("", 160).is_some());
        assert!(refuse_outbound("   ", 160).is_some());
        assert!(refuse_outbound("a\u{7}", 160).is_some());
        assert!(refuse_outbound(&"x".repeat(161), 160).is_some());
        assert!(refuse_outbound("line one\nline two", 160).is_none());
    }

    #[test]
    fn a_name_is_one_line() {
        assert!(refuse_name("K230-A", 24).is_none());
        assert!(refuse_name("two\nlines", 24).is_some());
        assert!(refuse_name(" ", 24).is_some());
        assert!(refuse_name(&"n".repeat(25), 24).is_some());
    }
}
