use crate::error::{CompileError, Result, Span};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TokenKind {
    Fn,
    Gpu,
    Var,
    If,
    Else,
    Elif,
    End,
    While,
    For,
    Parallel,
    In,
    Reduce,
    Return,
    Overlap,
    Cpu,
    Atomic,
    Extern,
    Spawn,
    Break,
    Continue,
    Switch,
    Case,
    Struct,
    Enum,
    Match,
    Import,
    True,
    False,
    Null,
    As,
    Sizeof,
    Ident,
    Int,
    Float,
    String,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Eq,
    EqEq,
    NotEq,
    Lt,
    Gt,
    Le,
    Ge,
    PlusEq,
    MinusEq,
    StarEq,
    SlashEq,
    AndAnd,
    OrOr,
    Is,
    Bang,
    Amp,
    LParen,
    RParen,
    LBrace,
    RBrace,
    LBracket,
    RBracket,
    Comma,
    Colon,
    ColonEq,
    Arrow,
    Dot,
    DotDot,
    Semi,
    Newline,
    Eof,
}

#[derive(Clone, Debug)]
pub struct Token {
    pub kind: TokenKind,
    pub span: Span,
    pub text: String,
}

struct Lexer<'a> {
    src: &'a [u8],
    i: usize,
    line: u32,
    col: u32,
}

impl<'a> Lexer<'a> {
    fn peek(&self) -> Option<u8> {
        self.src.get(self.i).copied()
    }

    fn peek_at(&self, n: usize) -> Option<u8> {
        self.src.get(self.i + n).copied()
    }

    fn bump(&mut self) -> Option<u8> {
        let c = self.peek()?;
        self.i += 1;
        if c == b'\n' {
            self.line += 1;
            self.col = 1;
        } else {
            self.col += 1;
        }
        Some(c)
    }

    fn span(&self) -> Span {
        Span::new(self.line, self.col)
    }

    fn token(&self, kind: TokenKind, span: Span, text: &str) -> Token {
        Token {
            kind,
            span,
            text: text.to_string(),
        }
    }

    fn err(&self, span: Span, message: &str) -> CompileError {
        CompileError::new(span, message)
    }

    fn skip_space_and_comments(&mut self) -> Result<()> {
        loop {
            match self.peek() {
                Some(b' ' | b'\t' | b'\r' | b'\n') => {
                    self.bump();
                }
                Some(b'/') if self.peek_at(1) == Some(b'/') => {
                    self.bump();
                    self.bump();
                    while let Some(c) = self.peek() {
                        if c == b'\n' {
                            break;
                        }
                        self.bump();
                    }
                }
                Some(b'/') if self.peek_at(1) == Some(b'*') => {
                    let span = self.span();
                    self.bump();
                    self.bump();
                    let mut closed = false;
                    while let Some(c) = self.bump() {
                        if c == b'*' && self.peek() == Some(b'/') {
                            self.bump();
                            closed = true;
                            break;
                        }
                    }
                    if !closed {
                        return Err(self.err(span, "unterminated block comment"));
                    }
                }
                _ => break,
            }
        }
        Ok(())
    }

    fn lex_number(&mut self, span: Span) -> Result<Token> {
        let start = self.i;
        if self.peek() == Some(b'0') && matches!(self.peek_at(1), Some(b'x' | b'X' | b'b' | b'B')) {
            self.bump();
            let is_hex = matches!(self.peek(), Some(b'x' | b'X'));
            self.bump();
            let digits = self.i;
            loop {
                match self.peek() {
                    Some(b'0'..=b'9' | b'_') => {
                        self.bump();
                    }
                    Some(b'a'..=b'f' | b'A'..=b'F') if is_hex => {
                        self.bump();
                    }
                    _ => break,
                }
            }
            if self.i == digits {
                return Err(self.err(span, "integer literal has no digits"));
            }
            let raw = std::str::from_utf8(&self.src[start..self.i]).unwrap();
            let text: String = raw.chars().filter(|c| *c != '_').collect();
            return Ok(self.token(TokenKind::Int, span, &text));
        }

        while matches!(self.peek(), Some(b'0'..=b'9' | b'_')) {
            self.bump();
        }
        let mut is_float = false;
        if self.peek() == Some(b'.') && matches!(self.peek_at(1), Some(b'0'..=b'9' | b'_')) {
            is_float = true;
            self.bump();
            while matches!(self.peek(), Some(b'0'..=b'9' | b'_')) {
                self.bump();
            }
        }
        if matches!(self.peek(), Some(b'e' | b'E')) {
            is_float = true;
            self.bump();
            if matches!(self.peek(), Some(b'+' | b'-')) {
                self.bump();
            }
            let exp = self.i;
            while matches!(self.peek(), Some(b'0'..=b'9' | b'_')) {
                self.bump();
            }
            if self.i == exp {
                return Err(self.err(span, "float literal is missing an exponent"));
            }
        }
        let raw = std::str::from_utf8(&self.src[start..self.i]).unwrap();
        let text: String = raw.chars().filter(|c| *c != '_').collect();
        let kind = if is_float {
            TokenKind::Float
        } else {
            TokenKind::Int
        };
        Ok(self.token(kind, span, &text))
    }

    fn lex_string(&mut self, span: Span, quote: u8) -> Result<Token> {
        self.bump();
        let mut out = String::new();
        loop {
            match self.bump() {
                None => return Err(self.err(span, "unterminated string")),
                Some(c) if c == quote => break,
                Some(b'\\') => {
                    let esc = self.bump().ok_or_else(|| self.err(span, "unterminated string"))?;
                    match esc {
                        b'n' => out.push('\n'),
                        b'r' => out.push('\r'),
                        b't' => out.push('\t'),
                        b'\\' => out.push('\\'),
                        b'"' => out.push('"'),
                        b'\'' => out.push('\''),
                        b'0' => out.push('\0'),
                        b'x' => {
                            let h1 = self.hex_digit(span)?;
                            let h2 = self.hex_digit(span)?;
                            out.push(char::from((h1 << 4) | h2));
                        }
                        _ => return Err(self.err(span, "unknown string escape")),
                    }
                }
                Some(b'\n') => return Err(self.err(span, "unterminated string")),
                Some(_) => self.push_char(&mut out),
            }
        }
        Ok(self.token(TokenKind::String, span, &out))
    }

    /// Appends the character whose first byte was just read. A character
    /// outside ASCII is several bytes, and they belong together.
    fn push_char(&mut self, out: &mut String) {
        let start = self.i - 1;
        while matches!(self.peek(), Some(0x80..=0xBF)) {
            self.bump();
        }
        out.push_str(std::str::from_utf8(&self.src[start..self.i]).unwrap());
    }

    fn lex_raw_string(&mut self, span: Span, quote: u8) -> Result<Token> {
        self.bump();
        let mut out = String::new();
        loop {
            match self.bump() {
                None => return Err(self.err(span, "unterminated string")),
                Some(c) if c == quote => break,
                Some(b'\n') => return Err(self.err(span, "unterminated string")),
                Some(_) => self.push_char(&mut out),
            }
        }
        Ok(self.token(TokenKind::String, span, &out))
    }

    fn hex_digit(&mut self, span: Span) -> Result<u8> {
        let c = self.bump().ok_or_else(|| self.err(span, "truncated hex escape"))?;
        match c {
            b'0'..=b'9' => Ok(c - b'0'),
            b'a'..=b'f' => Ok(c - b'a' + 10),
            b'A'..=b'F' => Ok(c - b'A' + 10),
            _ => Err(self.err(span, "invalid hex escape")),
        }
    }

    fn lex_ident(&mut self, span: Span) -> Token {
        let start = self.i;
        self.bump();
        while matches!(self.peek(), Some(b'a'..=b'z' | b'A'..=b'Z' | b'0'..=b'9' | b'_')) {
            self.bump();
        }
        let text = std::str::from_utf8(&self.src[start..self.i]).unwrap();
        let kind = keyword(text).unwrap_or(TokenKind::Ident);
        self.token(kind, span, text)
    }
}

fn keyword(s: &str) -> Option<TokenKind> {
    Some(match s {
        "fn" | "def" => TokenKind::Fn,
        "gpu" => TokenKind::Gpu,
        "var" => TokenKind::Var,
        "if" => TokenKind::If,
        "else" => TokenKind::Else,
        "elif" => TokenKind::Elif,
        "end" => TokenKind::End,
        "while" => TokenKind::While,
        "for" => TokenKind::For,
        "parallel" => TokenKind::Parallel,
        "in" => TokenKind::In,
        "reduce" => TokenKind::Reduce,
        "return" => TokenKind::Return,
        "overlap" => TokenKind::Overlap,
        "cpu" => TokenKind::Cpu,
        "atomic" => TokenKind::Atomic,
        "extern" => TokenKind::Extern,
        "spawn" => TokenKind::Spawn,
        "break" => TokenKind::Break,
        "continue" => TokenKind::Continue,
        "switch" => TokenKind::Switch,
        "case" => TokenKind::Case,
        "struct" => TokenKind::Struct,
        "enum" => TokenKind::Enum,
        "match" => TokenKind::Match,
        "import" => TokenKind::Import,
        "true" | "True" => TokenKind::True,
        "false" | "False" => TokenKind::False,
        "null" | "None" => TokenKind::Null,
        "and" => TokenKind::AndAnd,
        "or" => TokenKind::OrOr,
        "not" => TokenKind::Bang,
        "is" => TokenKind::Is,
        "as" => TokenKind::As,
        "sizeof" => TokenKind::Sizeof,
        _ => return None,
    })
}

pub fn lex(src: &str) -> Result<Vec<Token>> {
    let mut lx = Lexer {
        src: src.as_bytes(),
        i: 0,
        line: 1,
        col: 1,
    };
    let mut tokens = Vec::new();
    loop {
        lx.skip_space_and_comments()?;
        let span = lx.span();
        let Some(c) = lx.peek() else {
            tokens.push(lx.token(TokenKind::Eof, span, ""));
            break;
        };
        let tok = match c {
            b'\n' => {
                lx.bump();
                // Collapse a run of blank lines into one newline token.
                loop {
                    let save = (lx.i, lx.line, lx.col);
                    lx.skip_space_and_comments()?;
                    if lx.peek() == Some(b'\n') {
                        lx.bump();
                    } else {
                        lx.i = save.0;
                        lx.line = save.1;
                        lx.col = save.2;
                        break;
                    }
                }
                lx.token(TokenKind::Newline, span, "")
            }
            b'0'..=b'9' => lx.lex_number(span)?,
            b'"' => lx.lex_string(span, b'"')?,
            b'\'' => lx.lex_string(span, b'\'')?,
            b'r' | b'R' if matches!(lx.peek_at(1), Some(b'\'' | b'"')) => {
                lx.bump();
                let quote = lx.peek().unwrap();
                lx.lex_raw_string(span, quote)?
            }
            b'a'..=b'z' | b'A'..=b'Z' | b'_' => lx.lex_ident(span),
            b'+' => {
                lx.bump();
                if lx.peek() == Some(b'=') {
                    lx.bump();
                    lx.token(TokenKind::PlusEq, span, "+=")
                } else {
                    lx.token(TokenKind::Plus, span, "+")
                }
            }
            b'-' => {
                lx.bump();
                if lx.peek() == Some(b'>') {
                    lx.bump();
                    lx.token(TokenKind::Arrow, span, "->")
                } else if lx.peek() == Some(b'=') {
                    lx.bump();
                    lx.token(TokenKind::MinusEq, span, "-=")
                } else {
                    lx.token(TokenKind::Minus, span, "-")
                }
            }
            b'*' => {
                lx.bump();
                if lx.peek() == Some(b'=') {
                    lx.bump();
                    lx.token(TokenKind::StarEq, span, "*=")
                } else {
                    lx.token(TokenKind::Star, span, "*")
                }
            }
            b'/' => {
                lx.bump();
                if lx.peek() == Some(b'=') {
                    lx.bump();
                    lx.token(TokenKind::SlashEq, span, "/=")
                } else {
                    lx.token(TokenKind::Slash, span, "/")
                }
            }
            b'%' => {
                lx.bump();
                lx.token(TokenKind::Percent, span, "%")
            }
            b'=' => {
                lx.bump();
                if lx.peek() == Some(b'=') {
                    lx.bump();
                    lx.token(TokenKind::EqEq, span, "==")
                } else {
                    lx.token(TokenKind::Eq, span, "=")
                }
            }
            b'!' => {
                lx.bump();
                if lx.peek() == Some(b'=') {
                    lx.bump();
                    lx.token(TokenKind::NotEq, span, "!=")
                } else {
                    lx.token(TokenKind::Bang, span, "!")
                }
            }
            b'<' => {
                lx.bump();
                if lx.peek() == Some(b'=') {
                    lx.bump();
                    lx.token(TokenKind::Le, span, "<=")
                } else {
                    lx.token(TokenKind::Lt, span, "<")
                }
            }
            b'>' => {
                lx.bump();
                if lx.peek() == Some(b'=') {
                    lx.bump();
                    lx.token(TokenKind::Ge, span, ">=")
                } else {
                    lx.token(TokenKind::Gt, span, ">")
                }
            }
            b'&' => {
                lx.bump();
                if lx.peek() == Some(b'&') {
                    lx.bump();
                    lx.token(TokenKind::AndAnd, span, "&&")
                } else {
                    lx.token(TokenKind::Amp, span, "&")
                }
            }
            b'|' => {
                lx.bump();
                if lx.peek() == Some(b'|') {
                    lx.bump();
                    lx.token(TokenKind::OrOr, span, "||")
                } else {
                    return Err(lx.err(span, "'|' is not an operator; use '||'"));
                }
            }
            b'(' => {
                lx.bump();
                lx.token(TokenKind::LParen, span, "(")
            }
            b')' => {
                lx.bump();
                lx.token(TokenKind::RParen, span, ")")
            }
            b'{' => {
                lx.bump();
                lx.token(TokenKind::LBrace, span, "{")
            }
            b'}' => {
                lx.bump();
                lx.token(TokenKind::RBrace, span, "}")
            }
            b'[' => {
                lx.bump();
                lx.token(TokenKind::LBracket, span, "[")
            }
            b']' => {
                lx.bump();
                lx.token(TokenKind::RBracket, span, "]")
            }
            b',' => {
                lx.bump();
                lx.token(TokenKind::Comma, span, ",")
            }
            b':' => {
                lx.bump();
                if lx.peek() == Some(b'=') {
                    lx.bump();
                    lx.token(TokenKind::ColonEq, span, ":=")
                } else {
                    lx.token(TokenKind::Colon, span, ":")
                }
            }
            b';' => {
                lx.bump();
                lx.token(TokenKind::Semi, span, ";")
            }
            b'.' => {
                lx.bump();
                if lx.peek() == Some(b'.') {
                    lx.bump();
                    lx.token(TokenKind::DotDot, span, "..")
                } else {
                    lx.token(TokenKind::Dot, span, ".")
                }
            }
            _ => {
                return Err(lx.err(span, &format!("unexpected character '{}'", c as char)));
            }
        };
        tokens.push(tok);
    }
    Ok(tokens)
}
