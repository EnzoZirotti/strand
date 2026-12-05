use crate::ast::*;
use crate::error::{CompileError, Result, Span};
use crate::lexer::{Token, TokenKind};

struct Parser<'a> {
    tokens: &'a [Token],
    i: usize,
    paren: i32,
    until_end: i32,
}

impl<'a> Parser<'a> {
    fn current(&self) -> &Token {
        &self.tokens[self.i.min(self.tokens.len() - 1)]
    }

    fn kind(&self) -> TokenKind {
        self.current().kind
    }

    fn span(&self) -> Span {
        self.current().span
    }

    fn bump(&mut self) -> Token {
        let tok = self.current().clone();
        if self.kind() != TokenKind::Eof && self.i + 1 < self.tokens.len() {
            self.i += 1;
        }
        tok
    }

    fn eat(&mut self, kind: TokenKind) -> bool {
        if self.kind() == kind {
            self.bump();
            true
        } else {
            false
        }
    }

    fn expect(&mut self, kind: TokenKind, what: &str) -> Result<Token> {
        if self.kind() == kind {
            Ok(self.bump())
        } else {
            Err(CompileError::new(
                self.span(),
                format!("expected {what}, found {}", describe(self.kind())),
            ))
        }
    }

    fn error(&self, message: impl Into<String>) -> CompileError {
        CompileError::new(self.span(), message)
    }

    fn skip_nl(&mut self) {
        while self.kind() == TokenKind::Newline {
            self.bump();
        }
    }

    fn skip_sep(&mut self) {
        while matches!(self.kind(), TokenKind::Newline | TokenKind::Semi) {
            self.bump();
        }
    }

    fn skip_gap(&mut self, stmts: &mut Vec<Stmt>) {
        loop {
            match self.kind() {
                TokenKind::Newline => {
                    self.bump();
                }
                TokenKind::Semi => {
                    if let Some(stmt) = stmts.last_mut() {
                        stmt.semi = true;
                    }
                    self.bump();
                }
                _ => break,
            }
        }
    }

    fn skip_nl_nested(&mut self) {
        if self.paren > 0 {
            self.skip_nl();
        }
    }

    fn parse_program(&mut self) -> Result<Program> {
        let mut items = Vec::new();
        let mut loose = Vec::new();
        self.skip_sep();
        while self.kind() != TokenKind::Eof {
            if self.starts_item() {
                items.push(self.parse_item()?);
            } else {
                loose.push(self.parse_stmt()?);
            }
            self.skip_gap(&mut loose);
        }
        if !loose.is_empty() {
            let defined = items.iter().any(|item| {
                matches!(item, Item::Function { name, .. } if name == "main")
            });
            if defined {
                return Err(CompileError::new(loose[0].span, "main is already defined"));
            }
            let span = loose[0].span;
            items.push(Item::Function {
                gpu: false,
                name: "main".to_string(),
                params: Vec::new(),
                ret: None,
                body: loose,
                span,
            });
        }
        Ok(Program { items })
    }

    fn starts_item(&self) -> bool {
        matches!(
            self.kind(),
            TokenKind::Fn
                | TokenKind::Extern
                | TokenKind::Gpu
                | TokenKind::Struct
                | TokenKind::Enum
                | TokenKind::Import
        )
    }

    fn parse_item(&mut self) -> Result<Item> {
        let span = self.span();
        if self.eat(TokenKind::Import) {
            let tok = self.expect(TokenKind::String, "a file path string")?;
            return Ok(Item::Import { path: tok.text, span });
        }
        if self.eat(TokenKind::Struct) {
            return self.parse_struct(span);
        }
        if self.eat(TokenKind::Enum) {
            return self.parse_enum(span);
        }
        if self.eat(TokenKind::Extern) {
            self.expect(TokenKind::Fn, "'def'")?;
            let name = self.expect_ident()?;
            let params = self.parse_params_opt()?;
            let ret = self
                .parse_ret_type()?
                .unwrap_or(AstTy::Named("void".to_string(), span));
            return Ok(Item::Extern {
                name,
                params,
                ret,
                span,
            });
        }
        let gpu = if self.eat(TokenKind::Gpu) {
            self.expect(TokenKind::Fn, "'def'")?;
            true
        } else {
            self.expect(TokenKind::Fn, "a function or 'extern'")?;
            false
        };
        let name = self.expect_ident()?;
        let params = self.parse_params_opt()?;
        let ret = self.parse_ret_type()?;
        let body = self.parse_block()?;
        Ok(Item::Function {
            gpu,
            name,
            params,
            ret,
            body,
            span,
        })
    }

    fn parse_struct(&mut self, span: Span) -> Result<Item> {
        let name = self.expect_ident()?;
        self.skip_nl();
        let braced = self.kind() == TokenKind::LBrace;
        if braced {
            self.bump();
        } else {
            self.expect(TokenKind::Colon, "':'")?;
        }
        let mut fields = Vec::new();
        loop {
            self.skip_sep();
            if braced && self.eat(TokenKind::RBrace) {
                break;
            }
            if !braced && self.eat(TokenKind::End) {
                break;
            }
            if self.kind() == TokenKind::Eof {
                return Err(CompileError::new(self.span(), "a struct needs 'end'"));
            }
            let field_span = self.span();
            let field = self.expect_ident()?;
            self.expect(TokenKind::Colon, "':'")?;
            let ty = self.parse_type()?;
            fields.push(Param {
                name: field,
                ty,
                span: field_span,
            });
        }
        if fields.is_empty() {
            return Err(CompileError::new(span, "a struct needs a field"));
        }
        Ok(Item::Struct {
            name,
            fields,
            span,
        })
    }

    fn parse_enum(&mut self, span: Span) -> Result<Item> {
        let name = self.expect_ident()?;
        self.skip_nl();
        let braced = self.kind() == TokenKind::LBrace;
        if braced {
            self.bump();
        } else {
            self.expect(TokenKind::Colon, "':'")?;
        }
        let mut variants = Vec::new();
        loop {
            self.skip_sep();
            if braced && self.eat(TokenKind::RBrace) {
                break;
            }
            if !braced && self.eat(TokenKind::End) {
                break;
            }
            if self.kind() == TokenKind::Eof {
                return Err(CompileError::new(self.span(), "an enum needs 'end'"));
            }
            let variant_span = self.span();
            let variant = self.expect_ident()?;
            let mut fields = Vec::new();
            if self.eat(TokenKind::LParen) {
                self.skip_nl();
                if !self.eat(TokenKind::RParen) {
                    loop {
                        let field_span = self.span();
                        let field = self.expect_ident()?;
                        self.expect(TokenKind::Colon, "':'")?;
                        let ty = self.parse_type()?;
                        fields.push(Param {
                            name: field,
                            ty,
                            span: field_span,
                        });
                        self.skip_nl();
                        if self.eat(TokenKind::Comma) {
                            self.skip_nl();
                            if self.kind() == TokenKind::RParen {
                                break;
                            }
                            continue;
                        }
                        break;
                    }
                    self.expect(TokenKind::RParen, "')'")?;
                }
            }
            variants.push(Variant {
                name: variant,
                fields,
                span: variant_span,
            });
        }
        if variants.is_empty() {
            return Err(CompileError::new(span, "an enum needs a case"));
        }
        Ok(Item::Enum {
            name,
            variants,
            span,
        })
    }

    fn parse_switch(&mut self, span: Span) -> Result<Stmt> {
        self.bump();
        let expr = self.parse_expr()?;
        self.skip_nl();
        let braced = self.eat(TokenKind::LBrace);
        if !braced {
            self.expect(TokenKind::Colon, "':'")?;
        }
        let mut cases = Vec::new();
        let mut default = Vec::new();
        loop {
            self.skip_sep();
            if braced && self.eat(TokenKind::RBrace) {
                break;
            }
            if !braced && self.eat(TokenKind::End) {
                break;
            }
            if self.eat(TokenKind::Case) {
                let label = self.parse_expr()?;
                self.skip_nl();
                self.eat(TokenKind::Colon);
                let body = self.parse_switch_arm(braced)?;
                cases.push((label, body));
                continue;
            }
            if self.eat(TokenKind::Else) {
                self.skip_nl();
                self.eat(TokenKind::Colon);
                default = self.parse_switch_arm(braced)?;
                continue;
            }
            return Err(CompileError::new(self.span(), "expected 'case', 'else', or 'end'"));
        }
        Ok(Stmt {
            kind: StmtKind::Switch {
                expr,
                cases,
                default,
            },
            span,
            semi: false,
        })
    }

    fn parse_match(&mut self, span: Span) -> Result<Stmt> {
        self.bump();
        let expr = self.parse_expr()?;
        self.skip_nl();
        let braced = self.eat(TokenKind::LBrace);
        if !braced {
            self.expect(TokenKind::Colon, "':'")?;
        }
        let mut arms = Vec::new();
        let mut default = Vec::new();
        loop {
            self.skip_sep();
            if braced && self.eat(TokenKind::RBrace) {
                break;
            }
            if !braced && self.eat(TokenKind::End) {
                break;
            }
            if self.eat(TokenKind::Case) {
                let arm_span = self.span();
                let variant = self.expect_ident()?;
                let mut bindings = Vec::new();
                if self.eat(TokenKind::LParen) {
                    self.skip_nl();
                    if !self.eat(TokenKind::RParen) {
                        loop {
                            bindings.push(self.expect_ident()?);
                            self.skip_nl();
                            if self.eat(TokenKind::Comma) {
                                self.skip_nl();
                                if self.kind() == TokenKind::RParen {
                                    break;
                                }
                                continue;
                            }
                            break;
                        }
                        self.expect(TokenKind::RParen, "')'")?;
                    }
                }
                self.skip_nl();
                self.eat(TokenKind::Colon);
                let body = self.parse_switch_arm(braced)?;
                arms.push(MatchArm {
                    variant,
                    bindings,
                    body,
                    span: arm_span,
                });
                continue;
            }
            if self.eat(TokenKind::Else) {
                self.skip_nl();
                self.eat(TokenKind::Colon);
                default = self.parse_switch_arm(braced)?;
                continue;
            }
            return Err(CompileError::new(self.span(), "expected 'case', 'else', or 'end'"));
        }
        if arms.is_empty() {
            return Err(CompileError::new(span, "match needs a case"));
        }
        Ok(Stmt {
            kind: StmtKind::Match {
                expr,
                arms,
                default,
            },
            span,
            semi: false,
        })
    }

    fn parse_switch_arm(&mut self, braced: bool) -> Result<Vec<Stmt>> {
        let mut body = Vec::new();
        loop {
            self.skip_gap(&mut body);
            if matches!(
                self.kind(),
                TokenKind::Case | TokenKind::Else | TokenKind::End | TokenKind::Eof
            ) || (braced && self.kind() == TokenKind::RBrace)
            {
                break;
            }
            body.push(self.parse_stmt()?);
        }
        Ok(body)
    }

    fn peek_kind(&self) -> TokenKind {
        self.tokens
            .get(self.i + 1)
            .map(|tok| tok.kind)
            .unwrap_or(TokenKind::Eof)
    }

    fn looks_like_type(&self) -> bool {
        match self.kind() {
            TokenKind::Star => true,
            TokenKind::Ident => matches!(
                self.current().text.as_str(),
                "i8" | "byte"
                    | "i32"
                    | "i64"
                    | "int"
                    | "f32"
                    | "f64"
                    | "float"
                    | "bool"
                    | "void"
                    | "csv"
                    | "table"
                    | "text"
            ),
            _ => false,
        }
    }

    fn parse_ret_type(&mut self) -> Result<Option<AstTy>> {
        self.skip_nl();
        if self.eat(TokenKind::Arrow) || self.looks_like_type() {
            Ok(Some(self.parse_type()?))
        } else {
            Ok(None)
        }
    }

    fn expect_ident(&mut self) -> Result<String> {
        let tok = self.expect(TokenKind::Ident, "a name")?;
        Ok(tok.text)
    }

    fn parse_params_opt(&mut self) -> Result<Vec<Param>> {
        if self.kind() == TokenKind::LParen {
            self.parse_params()
        } else {
            Ok(Vec::new())
        }
    }

    fn parse_params(&mut self) -> Result<Vec<Param>> {
        self.expect(TokenKind::LParen, "'('")?;
        self.paren += 1;
        self.skip_nl();
        let mut params = Vec::new();
        if self.kind() != TokenKind::RParen {
            loop {
                let span = self.span();
                let name = self.expect_ident()?;
                self.eat(TokenKind::Colon);
                let ty = self.parse_type()?;
                params.push(Param { name, ty, span });
                self.skip_nl();
                if self.eat(TokenKind::Comma) {
                    self.skip_nl();
                    if self.kind() == TokenKind::RParen {
                        break;
                    }
                    continue;
                }
                break;
            }
        }
        self.expect(TokenKind::RParen, "')'")?;
        self.paren -= 1;
        Ok(params)
    }

    fn parse_type(&mut self) -> Result<AstTy> {
        self.skip_nl();
        let span = self.span();
        if self.eat(TokenKind::Star) {
            let inner = self.parse_type()?;
            return Ok(AstTy::Ptr(Box::new(inner)));
        }
        let tok = self.bump();
        let name = match tok.kind {
            TokenKind::Ident => tok.text,
            TokenKind::Fn
            | TokenKind::Gpu
            | TokenKind::Var
            | TokenKind::If
            | TokenKind::Else
            | TokenKind::While
            | TokenKind::For
            | TokenKind::Parallel
            | TokenKind::In
            | TokenKind::Reduce
            | TokenKind::Return
            | TokenKind::Overlap
            | TokenKind::Cpu
            | TokenKind::Atomic
            | TokenKind::Extern
            | TokenKind::Spawn
            | TokenKind::True
            | TokenKind::False
            | TokenKind::Null
            | TokenKind::As
            | TokenKind::Sizeof => {
                return Err(CompileError::new(
                    tok.span,
                    format!("'{}' is not a type", tok.text),
                ));
            }
            _ => {
                return Err(CompileError::new(
                    tok.span,
                    format!("expected a type, found {}", describe(tok.kind)),
                ));
            }
        };
        match name.as_str() {
            "i8" | "byte" | "i32" | "i64" | "int" | "f32" | "f64" | "float" | "bool" | "void"
            | "csv" | "table" | "text" => Ok(AstTy::Named(name, span)),
            _ => Ok(AstTy::Named(name, span)),
        }
    }

    fn parse_block(&mut self) -> Result<Vec<Stmt>> {
        self.skip_nl();
        let colon = self.eat(TokenKind::Colon);
        self.skip_nl();
        if self.kind() == TokenKind::LBrace || !colon {
            self.expect(TokenKind::LBrace, "':' or '{'")?;
            return self.parse_brace_body();
        }
        // An outer end already owns the following statements. This colon takes one statement.
        if self.until_end > 0 {
            return self.parse_one_body();
        }
        match self.classify_body() {
            BodyKind::UntilEnd => self.parse_until(true),
            BodyKind::UntilBranch => self.parse_until(false),
            BodyKind::One => self.parse_one_body(),
        }
    }

    fn parse_brace_body(&mut self) -> Result<Vec<Stmt>> {
        let mut stmts = Vec::new();
        self.skip_gap(&mut stmts);
        while self.kind() != TokenKind::RBrace && self.kind() != TokenKind::Eof {
            stmts.push(self.parse_stmt()?);
            self.skip_gap(&mut stmts);
        }
        self.expect(TokenKind::RBrace, "'}'")?;
        Ok(stmts)
    }

    fn classify_body(&self) -> BodyKind {
        let mut probe = Parser {
            tokens: self.tokens,
            i: self.i,
            paren: self.paren,
            until_end: self.until_end + 1,
        };
        let mut saw_stmt = false;
        loop {
            probe.skip_sep();
            match probe.kind() {
                TokenKind::End if saw_stmt => return BodyKind::UntilEnd,
                TokenKind::Else | TokenKind::Elif if saw_stmt => return BodyKind::UntilBranch,
                TokenKind::End | TokenKind::Else | TokenKind::Elif | TokenKind::RBrace
                | TokenKind::Eof => return BodyKind::One,
                _ => {
                    if probe.parse_stmt().is_err() {
                        return BodyKind::One;
                    }
                    saw_stmt = true;
                }
            }
        }
    }

    fn parse_until(&mut self, eat_end: bool) -> Result<Vec<Stmt>> {
        self.until_end += 1;
        let result = self.parse_until_inner(eat_end);
        self.until_end -= 1;
        result
    }

    fn parse_until_inner(&mut self, eat_end: bool) -> Result<Vec<Stmt>> {
        let mut stmts = Vec::new();
        loop {
            self.skip_gap(&mut stmts);
            if matches!(
                self.kind(),
                TokenKind::End
                    | TokenKind::Else
                    | TokenKind::Elif
                    | TokenKind::RBrace
                    | TokenKind::Eof
            ) {
                break;
            }
            stmts.push(self.parse_stmt()?);
        }
        if eat_end {
            self.expect(TokenKind::End, "'end'")?;
        }
        if stmts.is_empty() {
            return Err(self.error("expected a statement"));
        }
        Ok(stmts)
    }

    fn parse_one_body(&mut self) -> Result<Vec<Stmt>> {
        let mut stmts = vec![self.parse_stmt()?];
        loop {
            self.skip_nl();
            if self.kind() != TokenKind::Semi {
                break;
            }
            if let Some(stmt) = stmts.last_mut() {
                stmt.semi = true;
            }
            self.bump();
            self.skip_nl();
            if matches!(
                self.kind(),
                TokenKind::End
                    | TokenKind::Else
                    | TokenKind::Elif
                    | TokenKind::RBrace
                    | TokenKind::Eof
            ) {
                break;
            }
            stmts.push(self.parse_stmt()?);
        }
        Ok(stmts)
    }

    fn parse_stmt(&mut self) -> Result<Stmt> {
        let span = self.span();
        match self.kind() {
            TokenKind::Var => self.parse_let(span),
            TokenKind::Ident
                if self.peek_kind() == TokenKind::ColonEq || self.peek_kind() == TokenKind::Colon =>
            {
                self.parse_short_let(span)
            }
            TokenKind::If => self.parse_if(span),
            TokenKind::While => {
                self.bump();
                let cond = self.parse_expr()?;
                let body = self.parse_block()?;
                Ok(Stmt {
                    kind: StmtKind::While { cond, body },
                    span,
                semi: false,
                })
            }
            TokenKind::Break => {
                self.bump();
                Ok(Stmt {
                    kind: StmtKind::Break,
                    span,
                semi: false,
                })
            }
            TokenKind::Continue => {
                self.bump();
                Ok(Stmt {
                    kind: StmtKind::Continue,
                    span,
                semi: false,
                })
            }
            TokenKind::Switch => self.parse_switch(span),
            TokenKind::Match => self.parse_match(span),
            TokenKind::Parallel | TokenKind::For => self.parse_for(span),
            TokenKind::Return => {
                self.bump();
                let value = if matches!(
                    self.kind(),
                    TokenKind::Newline
                        | TokenKind::Semi
                        | TokenKind::RBrace
                        | TokenKind::End
                        | TokenKind::Else
                        | TokenKind::Elif
                        | TokenKind::Eof
                ) {
                    None
                } else {
                    Some(self.parse_expr()?)
                };
                Ok(Stmt {
                    kind: StmtKind::Return(value),
                    span,
                semi: false,
                })
            }
            TokenKind::Overlap => self.parse_overlap(span),
            TokenKind::Atomic => {
                self.bump();
                let lhs = self.parse_expr()?;
                self.expect(TokenKind::PlusEq, "'+='")?;
                let rhs = self.parse_expr()?;
                Ok(Stmt {
                    kind: StmtKind::AtomicAdd { lhs, rhs },
                    span,
                semi: false,
                })
            }
            _ => {
                let lhs = self.parse_expr()?;
                if let Some(op) = assign_op(self.kind()) {
                    self.bump();
                    let rhs = self.parse_expr()?;
                    Ok(Stmt {
                        kind: StmtKind::Set { lhs, op, rhs },
                        span,
                    semi: false,
                    })
                } else {
                    Ok(Stmt {
                        kind: StmtKind::Expr(lhs),
                        span,
                    semi: false,
                    })
                }
            }
        }
    }

    fn parse_short_let(&mut self, span: Span) -> Result<Stmt> {
        let name = self.expect_ident()?;
        if self.eat(TokenKind::ColonEq) {
            let init = self.parse_expr()?;
            return Ok(Stmt {
                kind: StmtKind::Let {
                    name,
                    ty: None,
                    init: Some(init),
                },
                span,
            semi: false,
            });
        }
        self.expect(TokenKind::Colon, "':'")?;
        let ty = Some(self.parse_type()?);
        let init = if self.eat(TokenKind::Eq) {
            Some(self.parse_expr()?)
        } else {
            None
        };
        Ok(Stmt {
            kind: StmtKind::Let { name, ty, init },
            span,
        semi: false,
        })
    }

    fn parse_let(&mut self, span: Span) -> Result<Stmt> {
        self.bump();
        let name = self.expect_ident()?;
        let ty = if self.eat(TokenKind::Colon) {
            Some(self.parse_type()?)
        } else {
            None
        };
        let init = if self.eat(TokenKind::Eq) {
            Some(self.parse_expr()?)
        } else {
            None
        };
        if ty.is_none() && init.is_none() {
            return Err(CompileError::new(
                span,
                format!("'{name}' needs a type or an initializer"),
            ));
        }
        Ok(Stmt {
            kind: StmtKind::Let { name, ty, init },
            span,
        semi: false,
        })
    }

    fn parse_if(&mut self, span: Span) -> Result<Stmt> {
        self.bump();
        self.finish_if(span)
    }

    fn finish_if(&mut self, span: Span) -> Result<Stmt> {
        let cond = self.parse_expr()?;
        let then_body = self.parse_block()?;
        self.skip_sep();
        let else_body = if self.eat(TokenKind::Elif) {
            vec![self.finish_if(self.span())?]
        } else if self.eat(TokenKind::Else) {
            self.skip_nl();
            if self.kind() == TokenKind::If {
                vec![self.parse_if(self.span())?]
            } else if self.eat(TokenKind::Elif) {
                vec![self.finish_if(self.span())?]
            } else {
                self.parse_block()?
            }
        } else {
            Vec::new()
        };
        Ok(Stmt {
            kind: StmtKind::If {
                cond,
                then_body,
                else_body,
            },
            span,
        semi: false,
        })
    }

    fn parse_for(&mut self, span: Span) -> Result<Stmt> {
        let parallel = self.eat(TokenKind::Parallel);
        self.expect(TokenKind::For, "'for'")?;
        let index = self.expect_ident()?;
        self.expect(TokenKind::In, "'in'")?;
        let (start, end) = if self.kind() == TokenKind::Ident
            && self.current().text == "range"
            && self.peek_kind() == TokenKind::LParen
        {
            let span = self.span();
            self.bump();
            self.expect(TokenKind::LParen, "'('")?;
            self.paren += 1;
            let first = self.parse_expr()?;
            let pair = if self.eat(TokenKind::Comma) {
                let second = self.parse_expr()?;
                (first, second)
            } else {
                (
                    Expr {
                        kind: ExprKind::Int("0".to_string()),
                        span,
                    },
                    first,
                )
            };
            self.paren -= 1;
            self.expect(TokenKind::RParen, "')'")?;
            pair
        } else {
            let start = self.parse_expr()?;
            self.expect(TokenKind::DotDot, "'..'")?;
            let end = self.parse_expr()?;
            (start, end)
        };
        let reduce = if parallel && self.eat(TokenKind::Reduce) {
            Some(self.expect_ident()?)
        } else {
            None
        };
        let body = self.parse_block()?;
        Ok(Stmt {
            kind: StmtKind::For {
                parallel,
                index,
                start,
                end,
                reduce,
                body,
            },
            span,
        semi: false,
        })
    }

    fn parse_overlap(&mut self, span: Span) -> Result<Stmt> {
        self.bump();
        self.skip_nl();
        self.eat(TokenKind::Colon);
        self.skip_nl();
        let braced = self.eat(TokenKind::LBrace);
        self.skip_sep();
        let mut cpu = None;
        let mut gpu = None;
        self.until_end += 1;
        while self.kind() != TokenKind::RBrace
            && self.kind() != TokenKind::End
            && self.kind() != TokenKind::Eof
        {
            if self.eat(TokenKind::Cpu) {
                if cpu.is_some() {
                    return Err(self.error("overlap already has a cpu block"));
                }
                cpu = Some(self.parse_block()?);
            } else if self.eat(TokenKind::Gpu) {
                if gpu.is_some() {
                    return Err(self.error("overlap already has a gpu block"));
                }
                gpu = Some(self.parse_block()?);
            } else {
                return Err(self.error("expected 'cpu' or 'gpu' inside overlap"));
            }
            self.skip_sep();
        }
        self.until_end -= 1;
        if braced {
            self.expect(TokenKind::RBrace, "'}'")?;
        } else {
            self.expect(TokenKind::End, "'end'")?;
        }
        let cpu = cpu.ok_or_else(|| CompileError::new(span, "overlap is missing a cpu block"))?;
        let gpu = gpu.ok_or_else(|| CompileError::new(span, "overlap is missing a gpu block"))?;
        Ok(Stmt {
            kind: StmtKind::Overlap { cpu, gpu },
            span,
        semi: false,
        })
    }

    fn parse_expr(&mut self) -> Result<Expr> {
        self.parse_prec(0)
    }

    fn parse_prec(&mut self, min: u8) -> Result<Expr> {
        let mut left = self.parse_prefix()?;
        loop {
            self.skip_nl_nested();
            let kind = self.kind();
            if matches!(
                kind,
                TokenKind::Newline
                    | TokenKind::Semi
                    | TokenKind::Eof
                    | TokenKind::RBrace
                    | TokenKind::RParen
                    | TokenKind::RBracket
                    | TokenKind::Comma
                    | TokenKind::LBrace
                    | TokenKind::Eq
                    | TokenKind::PlusEq
                    | TokenKind::MinusEq
                    | TokenKind::StarEq
                    | TokenKind::SlashEq
            ) {
                break;
            }
            if kind == TokenKind::Is && 35 >= min {
                self.bump();
                let negated = self.eat(TokenKind::Bang);
                let right = self.parse_prec(36)?;
                let span = left.span;
                left = Expr {
                    kind: ExprKind::Binary {
                        op: if negated { BinOp::Ne } else { BinOp::Eq },
                        left: Box::new(left),
                        right: Box::new(right),
                    },
                    span,
                };
                continue;
            }
            if kind == TokenKind::As && 80 >= min {
                self.bump();
                let ty = self.parse_type()?;
                let span = left.span;
                left = Expr {
                    kind: ExprKind::Cast {
                        expr: Box::new(left),
                        ty,
                    },
                    span,
                };
                continue;
            }
            if kind == TokenKind::Dot && 90 >= min {
                self.bump();
                let name_tok = self.bump_name("a name after '.'")?;
                let module = match &left.kind {
                    ExprKind::Var(name) => Some(name.clone()),
                    _ => None,
                };
                if let Some(module) = module {
                    if let Some(member) = module_member(&module, &name_tok.text) {
                        left = self.parse_module_call(member, name_tok.span)?;
                        continue;
                    }
                }
                let mut args = if self.kind() == TokenKind::LParen {
                    self.parse_args()?
                } else {
                    Vec::new()
                };
                args.insert(0, left);
                let span = name_tok.span;
                let name = data_method(&name_tok.text)
                    .map(|name| name.to_string())
                    .unwrap_or(name_tok.text);
                left = Expr {
                    kind: ExprKind::Call { name, args },
                    span,
                };
                continue;
            }
            if kind == TokenKind::LParen && 90 >= min {
                let args = self.parse_args()?;
                let span = left.span;
                let name = match &left.kind {
                    ExprKind::Var(name) => name.clone(),
                    _ => {
                        return Err(CompileError::new(span, "only a name can be called"));
                    }
                };
                left = Expr {
                    kind: ExprKind::Call { name, args },
                    span,
                };
                continue;
            }
            if kind == TokenKind::LBracket && 90 >= min {
                self.bump();
                self.paren += 1;
                let index = self.parse_expr()?;
                let index2 = if self.eat(TokenKind::Comma) {
                    Some(Box::new(self.parse_expr()?))
                } else {
                    None
                };
                self.paren -= 1;
                self.expect(TokenKind::RBracket, "']'")?;
                let span = left.span;
                left = Expr {
                    kind: ExprKind::Index {
                        base: Box::new(left),
                        index: Box::new(index),
                        index2,
                    },
                    span,
                };
                continue;
            }
            let Some((prec, right_assoc)) = bin_prec(kind) else {
                break;
            };
            if prec < min {
                break;
            }
            self.bump();
            let next_min = if right_assoc { prec } else { prec + 1 };
            let right = self.parse_prec(next_min)?;
            let span = left.span;
            left = Expr {
                kind: ExprKind::Binary {
                    op: bin_op(kind),
                    left: Box::new(left),
                    right: Box::new(right),
                },
                span,
            };
        }
        Ok(left)
    }

    fn parse_prefix(&mut self) -> Result<Expr> {
        self.skip_nl();
        let tok = self.current().clone();
        match tok.kind {
            TokenKind::Int => {
                self.bump();
                Ok(Expr {
                    kind: ExprKind::Int(tok.text),
                    span: tok.span,
                })
            }
            TokenKind::Float => {
                self.bump();
                Ok(Expr {
                    kind: ExprKind::Float(tok.text),
                    span: tok.span,
                })
            }
            TokenKind::String => {
                self.bump();
                Ok(Expr {
                    kind: ExprKind::Str(tok.text),
                    span: tok.span,
                })
            }
            TokenKind::True => {
                self.bump();
                Ok(Expr {
                    kind: ExprKind::Bool(true),
                    span: tok.span,
                })
            }
            TokenKind::False => {
                self.bump();
                Ok(Expr {
                    kind: ExprKind::Bool(false),
                    span: tok.span,
                })
            }
            TokenKind::Null => {
                self.bump();
                Ok(Expr {
                    kind: ExprKind::Null,
                    span: tok.span,
                })
            }
            TokenKind::Ident => {
                self.bump();
                Ok(Expr {
                    kind: ExprKind::Var(tok.text),
                    span: tok.span,
                })
            }
            TokenKind::Minus => {
                self.bump();
                let expr = self.parse_prec(70)?;
                Ok(Expr {
                    kind: ExprKind::Unary {
                        op: UnaryOp::Neg,
                        expr: Box::new(expr),
                    },
                    span: tok.span,
                })
            }
            TokenKind::Bang => {
                self.bump();
                let expr = self.parse_prec(70)?;
                Ok(Expr {
                    kind: ExprKind::Unary {
                        op: UnaryOp::Not,
                        expr: Box::new(expr),
                    },
                    span: tok.span,
                })
            }
            TokenKind::Star => {
                self.bump();
                let expr = self.parse_prec(70)?;
                Ok(Expr {
                    kind: ExprKind::Unary {
                        op: UnaryOp::Deref,
                        expr: Box::new(expr),
                    },
                    span: tok.span,
                })
            }
            TokenKind::Amp => {
                self.bump();
                let expr = self.parse_prec(70)?;
                Ok(Expr {
                    kind: ExprKind::Unary {
                        op: UnaryOp::Addr,
                        expr: Box::new(expr),
                    },
                    span: tok.span,
                })
            }
            TokenKind::Sizeof => {
                self.bump();
                self.expect(TokenKind::LParen, "'('")?;
                self.paren += 1;
                let ty = self.parse_type()?;
                self.expect(TokenKind::RParen, "')'")?;
                self.paren -= 1;
                Ok(Expr {
                    kind: ExprKind::Sizeof(ty),
                    span: tok.span,
                })
            }
            TokenKind::Spawn => {
                self.bump();
                let name_tok = self.expect(TokenKind::Ident, "a function name")?;
                let args = self.parse_args()?;
                Ok(Expr {
                    kind: ExprKind::Spawn {
                        name: name_tok.text,
                        args,
                    },
                    span: tok.span,
                })
            }
            TokenKind::LParen => {
                self.bump();
                self.paren += 1;
                let expr = self.parse_expr()?;
                self.expect(TokenKind::RParen, "')'")?;
                self.paren -= 1;
                Ok(expr)
            }
            _ => Err(CompileError::new(
                tok.span,
                format!("expected an expression, found {}", describe(tok.kind)),
            )),
        }
    }

    fn parse_args(&mut self) -> Result<Vec<Expr>> {
        self.expect(TokenKind::LParen, "'('")?;
        self.paren += 1;
        self.skip_nl();
        let mut args = Vec::new();
        if self.kind() != TokenKind::RParen {
            loop {
                args.push(self.parse_expr()?);
                self.skip_nl();
                if self.eat(TokenKind::Comma) {
                    self.skip_nl();
                    if self.kind() == TokenKind::RParen {
                        break;
                    }
                    continue;
                }
                break;
            }
        }
        self.expect(TokenKind::RParen, "')'")?;
        self.paren -= 1;
        Ok(args)
    }
}

fn assign_op(kind: TokenKind) -> Option<AssignOp> {
    Some(match kind {
        TokenKind::Eq => AssignOp::Eq,
        TokenKind::PlusEq => AssignOp::Add,
        TokenKind::MinusEq => AssignOp::Sub,
        TokenKind::StarEq => AssignOp::Mul,
        TokenKind::SlashEq => AssignOp::Div,
        _ => return None,
    })
}

fn bin_prec(kind: TokenKind) -> Option<(u8, bool)> {
    Some(match kind {
        TokenKind::OrOr => (20, false),
        TokenKind::AndAnd => (30, false),
        TokenKind::EqEq | TokenKind::NotEq => (35, false),
        TokenKind::Lt | TokenKind::Gt | TokenKind::Le | TokenKind::Ge => (40, false),
        TokenKind::Plus | TokenKind::Minus => (50, false),
        TokenKind::Star | TokenKind::Slash | TokenKind::Percent => (60, false),
        _ => return None,
    })
}

fn bin_op(kind: TokenKind) -> BinOp {
    match kind {
        TokenKind::Plus => BinOp::Add,
        TokenKind::Minus => BinOp::Sub,
        TokenKind::Star => BinOp::Mul,
        TokenKind::Slash => BinOp::Div,
        TokenKind::Percent => BinOp::Mod,
        TokenKind::EqEq => BinOp::Eq,
        TokenKind::NotEq => BinOp::Ne,
        TokenKind::Lt => BinOp::Lt,
        TokenKind::Gt => BinOp::Gt,
        TokenKind::Le => BinOp::Le,
        TokenKind::Ge => BinOp::Ge,
        TokenKind::AndAnd => BinOp::And,
        TokenKind::OrOr => BinOp::Or,
        _ => unreachable!("bin_op called for a non-operator"),
    }
}

enum BodyKind {
    One,
    UntilEnd,
    UntilBranch,
}

fn describe(kind: TokenKind) -> String {
    let name = match kind {
        TokenKind::Ident => "a name",
        TokenKind::Int => "an integer",
        TokenKind::Float => "a float",
        TokenKind::String => "a string",
        TokenKind::Newline => "newline",
        TokenKind::Eof => "end of file",
        TokenKind::Fn => "'def'",
        TokenKind::Elif => "'elif'",
        TokenKind::End => "'end'",
        TokenKind::Is => "'is'",
        TokenKind::Gpu => "'gpu'",
        TokenKind::Var => "'var'",
        TokenKind::If => "'if'",
        TokenKind::Else => "'else'",
        TokenKind::While => "'while'",
        TokenKind::For => "'for'",
        TokenKind::Parallel => "'parallel'",
        TokenKind::In => "'in'",
        TokenKind::Reduce => "'reduce'",
        TokenKind::Return => "'return'",
        TokenKind::Overlap => "'overlap'",
        TokenKind::Cpu => "'cpu'",
        TokenKind::Atomic => "'atomic'",
        TokenKind::Extern => "'extern'",
        TokenKind::Spawn => "'spawn'",
        TokenKind::Break => "'break'",
        TokenKind::Continue => "'continue'",
        TokenKind::Switch => "'switch'",
        TokenKind::Case => "'case'",
        TokenKind::Struct => "'struct'",
        TokenKind::Enum => "'enum'",
        TokenKind::Match => "'match'",
        TokenKind::Import => "'import'",
        TokenKind::True => "'true'",
        TokenKind::False => "'false'",
        TokenKind::Null => "'null'",
        TokenKind::As => "'as'",
        TokenKind::Sizeof => "'sizeof'",
        TokenKind::Plus => "'+'",
        TokenKind::Minus => "'-'",
        TokenKind::Star => "'*'",
        TokenKind::Slash => "'/'",
        TokenKind::Percent => "'%'",
        TokenKind::Eq => "'='",
        TokenKind::EqEq => "'=='",
        TokenKind::NotEq => "'!='",
        TokenKind::Lt => "'<'",
        TokenKind::Gt => "'>'",
        TokenKind::Le => "'<='",
        TokenKind::Ge => "'>='",
        TokenKind::PlusEq => "'+='",
        TokenKind::MinusEq => "'-='",
        TokenKind::StarEq => "'*='",
        TokenKind::SlashEq => "'/='",
        TokenKind::AndAnd => "'&&'",
        TokenKind::OrOr => "'||'",
        TokenKind::Bang => "'!'",
        TokenKind::Amp => "'&'",
        TokenKind::LParen => "'('",
        TokenKind::RParen => "')'",
        TokenKind::LBrace => "'{'",
        TokenKind::RBrace => "'}'",
        TokenKind::LBracket => "'['",
        TokenKind::RBracket => "']'",
        TokenKind::Comma => "','",
        TokenKind::Colon => "':'",
        TokenKind::ColonEq => "':='",
        TokenKind::Arrow => "'->'",
        TokenKind::Dot => "'.'",
        TokenKind::DotDot => "'..'",
        TokenKind::Semi => "';'",
    };
    name.to_string()
}

enum ModuleCall {
    Call(&'static str),
    Spawn,
    Missing(&'static str),
}

fn module_member(module: &str, method: &str) -> Option<ModuleCall> {
    match module {
        "file" => Some(match method {
            "open" => ModuleCall::Call("open"),
            "read" => ModuleCall::Call("read"),
            "write" => ModuleCall::Call("write"),
            "close" => ModuleCall::Call("close"),
            _ => ModuleCall::Missing("file has open, read, write, and close"),
        }),
        "thread" => Some(match method {
            "spawn" => ModuleCall::Spawn,
            "join" => ModuleCall::Call("join"),
            _ => ModuleCall::Missing("thread has spawn and join"),
        }),
        "data" => Some(match method {
            "i64" | "int" => ModuleCall::Call("data_i64"),
            "f64" | "float" => ModuleCall::Call("data_f64"),
            "f32" => ModuleCall::Call("data_f32"),
            "bytes" => ModuleCall::Call("data_bytes"),
            "len" => ModuleCall::Call("data_len"),
            "free" => ModuleCall::Call("data_free"),
            "sum" => ModuleCall::Call("data_sum"),
            "dot" => ModuleCall::Call("data_dot"),
            "matmul" => ModuleCall::Call("data_matmul"),
            _ => ModuleCall::Missing("data has i64, f64, f32, bytes, len, free, sum, dot, and matmul"),
        }),
        "math" => Some(match crate::math::lookup(method) {
            Some((name, _)) => ModuleCall::Call(name),
            None => ModuleCall::Missing(
                "math has sin, cos, sqrt, abs, min, max, pi, and the other numeric calls",
            ),
        }),
        "csv" | "table" => match method {
            "parse" => Some(ModuleCall::Call("table_parse")),
            _ => match table_method(method) {
                Some(name) => Some(ModuleCall::Call(name)),
                None => Some(ModuleCall::Missing(
                    "csv and table have parse, rows, cols, set, sort, sum, free, and the other table calls",
                )),
            },
        },
        "list" => Some(match method {
            "new" => ModuleCall::Call("list_new"),
            "parse_json" => ModuleCall::Call("list_parse_json"),
            "push" => ModuleCall::Call("list_push"),
            "push_num" => ModuleCall::Call("list_push_num"),
            "pop" => ModuleCall::Call("list_pop"),
            "get" => ModuleCall::Call("list_get"),
            "num" => ModuleCall::Call("list_num"),
            "set" => ModuleCall::Call("list_set"),
            "set_num" => ModuleCall::Call("list_set_num"),
            "del" => ModuleCall::Call("list_del"),
            "len" => ModuleCall::Call("list_len"),
            "find" => ModuleCall::Call("list_find"),
            "has" => ModuleCall::Call("list_has"),
            "join" => ModuleCall::Call("list_join"),
            "sort" => ModuleCall::Call("list_sort"),
            "sort_num" => ModuleCall::Call("list_sort_num"),
            "reverse" => ModuleCall::Call("list_reverse"),
            "slice" => ModuleCall::Call("list_slice"),
            "clear" => ModuleCall::Call("list_clear"),
            "json" => ModuleCall::Call("list_json"),
            "free" => ModuleCall::Call("list_free"),
            _ => ModuleCall::Missing("list has new, parse_json, push, pop, get, set, del, len, find, has, join, sort, reverse, slice, clear, json, and free"),
        }),
        "map" => Some(match method {
            "new" => ModuleCall::Call("map_new"),
            "parse_json" => ModuleCall::Call("map_parse_json"),
            "set" => ModuleCall::Call("map_set"),
            "set_num" => ModuleCall::Call("map_set_num"),
            "get" => ModuleCall::Call("map_get"),
            "get_or" => ModuleCall::Call("map_get_or"),
            "num" => ModuleCall::Call("map_num"),
            "has" => ModuleCall::Call("map_has"),
            "del" => ModuleCall::Call("map_del"),
            "len" => ModuleCall::Call("dict_len"),
            "keys" => ModuleCall::Call("map_keys"),
            "values" => ModuleCall::Call("map_values"),
            "clear" => ModuleCall::Call("map_clear"),
            "json" => ModuleCall::Call("map_json"),
            "free" => ModuleCall::Call("map_free"),
            _ => ModuleCall::Missing("map has new, parse_json, set, get, get_or, num, has, del, len, keys, values, clear, json, and free"),
        }),
        "random" => Some(match method {
            "seed" => ModuleCall::Call("rand_seed"),
            "float" => ModuleCall::Call("rand_float"),
            "range" => ModuleCall::Call("rand_range"),
            "uniform" => ModuleCall::Call("rand_uniform"),
            "normal" => ModuleCall::Call("rand_normal"),
            "shuffle" => ModuleCall::Call("rand_shuffle"),
            "choice" => ModuleCall::Call("rand_choice"),
            _ => ModuleCall::Missing("random has seed, float, range, uniform, normal, shuffle, and choice"),
        }),
        "crypto" => Some(match method {
            "sha256" => ModuleCall::Call("crypto_sha256"),
            "hmac_sha256" => ModuleCall::Call("crypto_hmac_sha256"),
            "hmac_sha256_b64url" => ModuleCall::Call("crypto_hmac_sha256_b64url"),
            "pbkdf2" => ModuleCall::Call("crypto_pbkdf2"),
            "eq" => ModuleCall::Call("crypto_eq"),
            "base64_encode" | "b64_encode" => ModuleCall::Call("crypto_b64_enc"),
            "base64_decode" | "b64_decode" => ModuleCall::Call("crypto_b64_dec"),
            "base64url_encode" | "b64url_encode" => ModuleCall::Call("crypto_b64url_enc"),
            "base64url_decode" | "b64url_decode" => ModuleCall::Call("crypto_b64url_dec"),
            "url_encode" => ModuleCall::Call("crypto_url_enc"),
            "url_decode" => ModuleCall::Call("crypto_url_dec"),
            "random_hex" => ModuleCall::Call("crypto_random_hex"),
            "uuid" => ModuleCall::Call("crypto_uuid"),
            _ => ModuleCall::Missing("crypto has sha256, hmac_sha256, hmac_sha256_b64url, pbkdf2, eq, base64_encode, base64_decode, base64url_encode, base64url_decode, url_encode, url_decode, random_hex, and uuid"),
        }),
        "logger" => Some(match method {
            "level" => ModuleCall::Call("log_level"),
            "file" => ModuleCall::Call("log_file"),
            "json" => ModuleCall::Call("log_json"),
            "debug" => ModuleCall::Call("log_debug"),
            "info" => ModuleCall::Call("log_info"),
            "warn" => ModuleCall::Call("log_warn"),
            "error" => ModuleCall::Call("log_error"),
            _ => ModuleCall::Missing("logger has level, file, json, debug, info, warn, and error"),
        }),
        "db" => Some(match method {
            "open" => ModuleCall::Call("db_open"),
            "close" => ModuleCall::Call("db_close"),
            "last_error" => ModuleCall::Call("db_last_error"),
            "changes" => ModuleCall::Call("db_changes"),
            "last_id" => ModuleCall::Call("db_last_id"),
            "exec" => ModuleCall::Call("db_exec"),
            "exec_params" => ModuleCall::Call("db_exec_params"),
            "query" => ModuleCall::Call("db_query"),
            "query_params" => ModuleCall::Call("db_query_params"),
            "query_one" => ModuleCall::Call("db_query_one"),
            "query_one_params" => ModuleCall::Call("db_query_one_params"),
            "scalar" => ModuleCall::Call("db_scalar"),
            "scalar_params" => ModuleCall::Call("db_scalar_params"),
            "begin" => ModuleCall::Call("db_begin"),
            "commit" => ModuleCall::Call("db_commit"),
            "rollback" => ModuleCall::Call("db_rollback"),
            "tables" => ModuleCall::Call("db_tables"),
            "schema" => ModuleCall::Call("db_schema"),
            "load_table" => ModuleCall::Call("db_load_table"),
            "load_csv" => ModuleCall::Call("db_load_csv"),
            "dump_sql" => ModuleCall::Call("db_dump_sql"),
            _ => ModuleCall::Missing("db has open, close, exec, exec_params, query, query_params, query_one, query_one_params, scalar, scalar_params, begin, commit, rollback, tables, schema, load_table, load_csv, dump_sql, last_error, changes, and last_id"),
        }),
        "web" => Some(match method {
            "app" => ModuleCall::Call("web_app"),
            "html_escape" => ModuleCall::Call("web_html_escape"),
            "render_string" => ModuleCall::Call("web_render_string"),
            "render_file" => ModuleCall::Call("web_render_file"),
            _ => ModuleCall::Missing("web has app, html_escape, render_string, and render_file"),
        }),
        _ => None,
    }
}

fn table_method(method: &str) -> Option<&'static str> {
    Some(match method {
        "rows" => "csv_rows",
        "cols" => "csv_cols",
        "num" => "csv_num",
        "sum" => "csv_sum",
        "min" => "csv_min",
        "max" => "csv_max",
        "mean" => "csv_mean",
        "count" => "csv_count",
        "free" => "csv_free",
        "set" => "csv_set",
        "set_num" => "csv_set_num",
        "add_row" => "csv_add_row",
        "add_col" => "csv_add_col",
        "drop_row" => "csv_drop_row",
        "drop_col" => "csv_drop_col",
        "clear" => "csv_clear",
        "sort" => "csv_sort",
        "sort_num" => "csv_sort_num",
        "unique" => "csv_unique",
        "select_eq" => "csv_select_eq",
        "select_num" => "csv_select_num",
        "append" => "csv_append",
        "hstack" => "csv_hstack",
        "scale_col" => "csv_scale_col",
        "add_col_num" => "csv_add_col_num",
        "group_sum" => "csv_group_sum",
        "group_mean" => "csv_group_mean",
        "group_min" => "csv_group_min",
        "group_max" => "csv_group_max",
        "group_count" => "csv_group_count",
        "header" => "csv_header",
        "pick" => "csv_pick",
        "median" => "csv_median",
        "stdev" => "csv_stdev",
        "var" => "csv_var",
        "quantile" => "csv_quantile",
        "corr" => "csv_corr",
        "counts" => "csv_counts",
        "describe" => "csv_describe",
        "drop_na" => "csv_drop_na",
        "fill" => "csv_fill",
        "rename" => "csv_rename",
        "head" => "csv_head",
        "tail" => "csv_tail",
        "top" => "csv_top",
        "bottom" => "csv_bottom",
        "join" => "csv_join",
        "left_join" => "csv_left_join",
        "calc" => "csv_calc",
        "cumsum" => "csv_cumsum",
        "rank" => "csv_rank",
        "clip" => "csv_clip",
        "round_col" => "csv_round_col",
        "abs_col" => "csv_abs_col",
        "select_ne" => "csv_select_ne",
        "between" => "csv_between",
        "right_join" => "csv_right_join",
        "outer_join" => "csv_outer_join",
        "anti_join" => "csv_anti_join",
        "pivot" => "csv_pivot",
        "melt" => "csv_melt",
        "transpose" => "csv_transpose",
        "dummies" => "csv_dummies",
        "bin" => "csv_bin",
        "qcut" => "csv_qcut",
        "replace" => "csv_replace",
        "lower_col" => "csv_lower_col",
        "upper_col" => "csv_upper_col",
        "trim_col" => "csv_trim_col",
        "select_has" => "csv_select_has",
        "select_starts" => "csv_select_starts",
        "select_ends" => "csv_select_ends",
        "select_in" => "csv_select_in",
        "shift" => "csv_shift",
        "diff" => "csv_diff",
        "pct" => "csv_pct",
        "fill_down" => "csv_fill_down",
        "fill_up" => "csv_fill_up",
        "coalesce" => "csv_coalesce",
        "nunique" => "csv_nunique",
        "names" => "csv_names",
        "mode" => "csv_mode",
        "prod" => "csv_prod",
        "sem" => "csv_sem",
        "mad" => "csv_mad",
        "skew" => "csv_skew",
        "kurtosis" => "csv_kurtosis",
        "cov" => "csv_cov",
        "log_col" => "csv_log_col",
        "log10_col" => "csv_log10_col",
        "exp_col" => "csv_exp_col",
        "sqrt_col" => "csv_sqrt_col",
        "pow_col" => "csv_pow_col",
        "zscore" => "csv_zscore",
        "minmax" => "csv_minmax",
        "percent_rank" => "csv_percent_rank",
        "dense_rank" => "csv_dense_rank",
        "row_number" => "csv_row_number",
        "ntile" => "csv_ntile",
        "rolling_mean" => "csv_rolling_mean",
        "rolling_sum" => "csv_rolling_sum",
        "cumprod" => "csv_cumprod",
        "cummin" => "csv_cummin",
        "cummax" => "csv_cummax",
        "sample" => "csv_sample",
        "corr_matrix" => "csv_corr_matrix",
        "outliers" => "csv_outliers",
        "group_nunique" => "csv_group_nunique",
        "linreg" => "csv_linreg",
        "predict" => "csv_predict",
        "resid" => "csv_resid",
        "logistic" => "csv_logistic",
        "mae" => "csv_mae",
        "rmse" => "csv_rmse",
        "mape" => "csv_mape",
        "errors" => "csv_errors",
        "histogram" => "csv_histogram",
        "crosstab" => "csv_crosstab",
        "ewma" => "csv_ewma",
        "acf" => "csv_acf",
        "kmeans" => "csv_kmeans",
        "mark" => "csv_mark",
        "chart" => "csv_chart",
        "apply_line" => "csv_apply_line",
        "profile" => "csv_profile",
        "date_col" => "csv_date_col",
        "group_linreg" => "csv_group_linreg",
        "group_corr" => "csv_group_corr",
        "mlinreg" => "csv_mlinreg",
        "replace_part" => "csv_replace_part",
        "match_col" => "csv_match_col",
        "replace_re" => "csv_replace_re",
        "asof" => "csv_asof",
        "query" => "csv_query",
        "time_col" => "csv_time_col",
        "confusion" => "csv_confusion",
        "tree" => "csv_tree",
        "csv" => "csv_text",
        "tsv" => "tsv_text",
        "json" => "json_text",
        "ini" => "ini_text",
        _ => return None,
    })
}

fn data_method(method: &str) -> Option<&'static str> {
    if let Some(name) = table_method(method) {
        return Some(match method {
            "count" => "value_count",
            "free" => "value_free",
            "json" => "value_json",
            "set" => "value_set",
            "set_num" => "value_set_num",
            "num" => "value_num",
            "clear" => "value_clear",
            "sort" => "value_sort",
            "sort_num" => "value_sort_num",
            "join" => "value_join",
            "query" => "value_query",
            "header" => "value_header",
            _ => name,
        });
    }
    Some(match method {
        "len" => "value_len",
        "slice" => "value_slice",
        "find" => "value_find",
        "count" => "value_count",
        "contains" => "text_contains",
        "starts" => "text_starts",
        "ends" => "text_ends",
        "lower" => "text_lower",
        "upper" => "text_upper",
        "trim" => "text_trim",
        "replace" => "text_replace",
        "replace_all" => "text_replace_all",
        "match_re" => "text_match_re",
        "replace_re" => "text_replace_re",
        "lines" => "text_lines",
        "split" => "text_split",
        "eq" => "text_eq",
        "get" => "value_get",
        "get_or" => "map_get_or",
        "has" => "value_has",
        "del" => "value_del",
        "push" => "list_push",
        "push_num" => "list_push_num",
        "pop" => "list_pop",
        "reverse" => "list_reverse",
        "keys" => "map_keys",
        "values" => "map_values",
        "close" => "value_close",
        "exec" => "db_exec",
        "exec_params" => "db_exec_params",
        "query_params" => "db_query_params",
        "query_one" => "db_query_one",
        "query_one_params" => "db_query_one_params",
        "scalar" => "db_scalar",
        "scalar_params" => "db_scalar_params",
        "begin" => "db_begin",
        "commit" => "db_commit",
        "rollback" => "db_rollback",
        "tables" => "db_tables",
        "schema" => "db_schema",
        "load_table" => "db_load_table",
        "load_csv" => "db_load_csv",
        "dump_sql" => "db_dump_sql",
        "last_error" => "db_last_error",
        "changes" => "db_changes",
        "last_id" => "db_last_id",
        "post" => "web_post",
        "put" => "web_put",
        "patch" => "web_patch",
        "delete" => "web_delete",
        "route" => "web_route",
        "use" => "web_use",
        "after" => "web_after",
        "on_error" => "web_on_error",
        "static_dir" => "web_static",
        "templates" => "web_templates",
        "secret" => "web_secret",
        "config" => "value_config",
        "listen" => "web_listen",
        "listen_host" => "web_listen_host",
        "start" => "web_start",
        "port" => "web_port",
        "stop" => "web_stop",
        "dispatch" => "web_dispatch",
        "method" => "web_method",
        "path" => "web_path",
        "raw_query" => "web_raw_query",
        "body" => "web_body",
        "remote" => "web_remote",
        "param" => "web_param",
        "query_or" => "web_query_or",
        "header" => "web_header",
        "form" => "web_form",
        "json_body" => "web_json_body",
        "json_list" => "web_json_list",
        "cookie" => "web_cookie",
        "session_get" => "web_session_get",
        "session_set" => "web_session_set",
        "session_del" => "web_session_del",
        "session_clear" => "web_session_clear",
        "local_set" => "web_local_set",
        "local_get" => "web_local_get",
        "status" => "web_status",
        "get_status" => "web_get_status",
        "set_header" => "web_set_header",
        "set_cookie" => "web_set_cookie",
        "set_cookie_opts" => "web_set_cookie_opts",
        "clear_cookie" => "web_clear_cookie",
        "send" => "web_send",
        "text" => "web_resp_text",
        "html" => "web_resp_html",
        "redirect" => "web_redirect",
        "send_file" => "web_send_file",
        "render" => "web_render",
        "abort" => "web_abort",
        "free" => "value_free",
        _ => return None,
    })
}

fn is_name(kind: TokenKind) -> bool {
    matches!(
        kind,
        TokenKind::Ident
            | TokenKind::Fn
            | TokenKind::Gpu
            | TokenKind::Var
            | TokenKind::If
            | TokenKind::Else
            | TokenKind::Elif
            | TokenKind::Is
            | TokenKind::While
            | TokenKind::For
            | TokenKind::Parallel
            | TokenKind::In
            | TokenKind::Reduce
            | TokenKind::Return
            | TokenKind::Overlap
            | TokenKind::Cpu
            | TokenKind::Atomic
            | TokenKind::Extern
            | TokenKind::Spawn
            | TokenKind::Import
            | TokenKind::True
            | TokenKind::False
            | TokenKind::Null
            | TokenKind::As
            | TokenKind::Sizeof
    )
}

impl<'a> Parser<'a> {
    fn bump_name(&mut self, what: &str) -> Result<Token> {
        let tok = self.current().clone();
        if !is_name(tok.kind) {
            return Err(CompileError::new(
                tok.span,
                format!("expected {what}, found {}", describe(tok.kind)),
            ));
        }
        self.bump();
        Ok(tok)
    }

    fn parse_module_call(&mut self, member: ModuleCall, span: Span) -> Result<Expr> {
        match member {
            ModuleCall::Missing(message) => Err(CompileError::new(span, message)),
            ModuleCall::Call(name) => {
                let args = if self.kind() == TokenKind::LParen {
                    self.parse_args()?
                } else {
                    Vec::new()
                };
                Ok(Expr {
                    kind: ExprKind::Call {
                        name: name.to_string(),
                        args,
                    },
                    span,
                })
            }
            ModuleCall::Spawn => {
                if self.kind() != TokenKind::LParen {
                    return Err(CompileError::new(
                        span,
                        "write thread.spawn(function, arguments)",
                    ));
                }
                let args = self.parse_args()?;
                let Some(first) = args.first() else {
                    return Err(CompileError::new(
                        span,
                        "write thread.spawn(function, arguments)",
                    ));
                };
                let name = match &first.kind {
                    ExprKind::Var(name) => name.clone(),
                    _ => {
                        return Err(CompileError::new(
                            first.span,
                            "thread.spawn's first argument is the function name",
                        ));
                    }
                };
                Ok(Expr {
                    kind: ExprKind::Spawn {
                        name,
                        args: args.into_iter().skip(1).collect(),
                    },
                    span,
                })
            }
        }
    }
}

pub fn parse(tokens: &[Token]) -> Result<Program> {
    if tokens.is_empty() {
        return Err(CompileError::bare("empty token stream"));
    }
    let mut parser = Parser {
        tokens,
        i: 0,
        paren: 0,
        until_end: 0,
    };
    parser.parse_program()
}
