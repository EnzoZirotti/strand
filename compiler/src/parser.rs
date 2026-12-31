use std::collections::{HashMap, HashSet};

use crate::ast::*;
use crate::error::{CompileError, Result, Span};
use crate::lexer::{Token, TokenKind};

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum ColonMode {
    Block,
    One,
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
enum Frame {
    TopLevel { started: bool },
    Brace,
    EndBlock { saw_stmt: bool },
    IfThen { saw_stmt: bool },
    IfAfter,
    OneStmt { need_stmt: bool },
    Switch { braced: bool, in_arm: bool },
    Match { braced: bool, in_arm: bool },
    Overlap { braced: bool, in_arm: bool },
}

struct Parser<'a> {
    tokens: &'a [Token],
    i: usize,
    paren: i32,
    in_value_fn: bool,
    decisions: HashMap<usize, ColonMode>,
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
        let (gpu, name, params, ret) = self.parse_fn_header()?;
        let prev_in_value_fn = self.in_value_fn;
        self.in_value_fn = ret.is_some() || name == "main";
        let res = self.parse_block(false);
        self.in_value_fn = prev_in_value_fn;
        let (body, _) = res?;
        Ok(Item::Function {
            gpu,
            name,
            params,
            ret,
            body,
            span,
        })
    }

    fn parse_fn_header(&mut self) -> Result<(bool, String, Vec<Param>, Option<AstTy>)> {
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
        Ok((gpu, name, params, ret))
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

    fn parse_block(&mut self, allow_branch: bool) -> Result<(Vec<Stmt>, bool)> {
        self.skip_nl();
        let colon_idx = self.i;
        let colon_line = self.span().line;
        let colon = self.eat(TokenKind::Colon);
        self.skip_nl();
        let after_colon_nl = colon && self.span().line > colon_line;
        if self.kind() == TokenKind::LBrace || !colon {
            self.expect(TokenKind::LBrace, "':' or '{'")?;
            return Ok((self.parse_brace_body()?, false));
        }
        let mode = self.decisions.get(&colon_idx).copied().unwrap_or(if after_colon_nl {
            ColonMode::Block
        } else {
            ColonMode::One
        });
        match mode {
            ColonMode::Block => self.parse_until_block(allow_branch),
            ColonMode::One => Ok((self.parse_one_body()?, false)),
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

    fn parse_until_block(&mut self, allow_branch: bool) -> Result<(Vec<Stmt>, bool)> {
        let mut stmts = Vec::new();
        loop {
            self.skip_gap(&mut stmts);
            if self.kind() == TokenKind::End {
                self.bump();
                if stmts.is_empty() {
                    return Err(self.error("expected a statement"));
                }
                return Ok((stmts, true));
            }
            if allow_branch && matches!(self.kind(), TokenKind::Elif | TokenKind::Else) {
                if stmts.is_empty() {
                    return Err(self.error("expected a statement"));
                }
                return Ok((stmts, false));
            }
            if matches!(
                self.kind(),
                TokenKind::Elif | TokenKind::Else | TokenKind::RBrace | TokenKind::Eof
            ) {
                return Err(self.error("expected 'end'"));
            }
            stmts.push(self.parse_stmt()?);
        }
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
            TokenKind::If => self.parse_if(span),
            TokenKind::While => {
                self.bump();
                let cond = self.parse_expr()?;
                let (body, _) = self.parse_block(false)?;
                Ok(Stmt {
                    kind: StmtKind::While { cond, body },
                    span,
                    semi: false,
                })
            }
            TokenKind::Switch => self.parse_switch(span),
            TokenKind::Match => self.parse_match(span),
            TokenKind::Parallel | TokenKind::For => self.parse_for(span),
            TokenKind::Overlap => self.parse_overlap(span),
            _ => self.parse_simple_stmt(span),
        }
    }

    fn parse_simple_stmt(&mut self, span: Span) -> Result<Stmt> {
        match self.kind() {
            TokenKind::Var => self.parse_let(span),
            TokenKind::Ident
                if self.peek_kind() == TokenKind::ColonEq || self.peek_kind() == TokenKind::Colon =>
            {
                self.parse_short_let(span)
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
            TokenKind::Return => {
                self.bump();
                let next_starts_expr = matches!(
                    self.kind(),
                    TokenKind::Int
                        | TokenKind::Float
                        | TokenKind::String
                        | TokenKind::True
                        | TokenKind::False
                        | TokenKind::Null
                        | TokenKind::Ident
                        | TokenKind::Minus
                        | TokenKind::Bang
                        | TokenKind::Star
                        | TokenKind::Amp
                        | TokenKind::Sizeof
                        | TokenKind::Spawn
                        | TokenKind::LParen
                );
                let next_is_assign_stmt = self.kind() == TokenKind::Ident
                    && matches!(
                        self.peek_kind(),
                        TokenKind::Eq
                            | TokenKind::ColonEq
                            | TokenKind::PlusEq
                            | TokenKind::MinusEq
                            | TokenKind::StarEq
                            | TokenKind::SlashEq
                            | TokenKind::Colon
                    );
                let void_new_line = !self.in_value_fn && self.span().line > span.line;
                let value = if !next_starts_expr || next_is_assign_stmt || void_new_line {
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
        let (then_body, closed_by_end) = self.parse_block(true)?;
        let else_body = if closed_by_end {
            Vec::new()
        } else {
            let before_sep = self.i;
            self.skip_sep();
            if self.eat(TokenKind::Elif) {
                vec![self.finish_if(self.span())?]
            } else if self.eat(TokenKind::Else) {
                self.skip_nl();
                if self.kind() == TokenKind::If {
                    vec![self.parse_if(self.span())?]
                } else if self.eat(TokenKind::Elif) {
                    vec![self.finish_if(self.span())?]
                } else {
                    self.parse_block(false)?.0
                }
            } else {
                self.i = before_sep;
                Vec::new()
            }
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

    fn parse_for_header(&mut self) -> Result<(bool, String, Expr, Expr, Option<String>)> {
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
        Ok((parallel, index, start, end, reduce))
    }

    fn parse_for(&mut self, span: Span) -> Result<Stmt> {
        let (parallel, index, start, end, reduce) = self.parse_for_header()?;
        let (body, _) = self.parse_block(false)?;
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
        while self.kind() != TokenKind::RBrace
            && self.kind() != TokenKind::End
            && self.kind() != TokenKind::Eof
        {
            if self.eat(TokenKind::Cpu) {
                if cpu.is_some() {
                    return Err(self.error("overlap already has a cpu block"));
                }
                cpu = Some(self.parse_overlap_arm(braced)?);
            } else if self.eat(TokenKind::Gpu) {
                if gpu.is_some() {
                    return Err(self.error("overlap already has a gpu block"));
                }
                gpu = Some(self.parse_overlap_arm(braced)?);
            } else {
                return Err(self.error("expected 'cpu' or 'gpu' inside overlap"));
            }
            self.skip_sep();
        }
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

    fn parse_overlap_arm(&mut self, overlap_braced: bool) -> Result<Vec<Stmt>> {
        self.skip_nl();
        let colon = self.eat(TokenKind::Colon);
        self.skip_nl();
        if self.kind() == TokenKind::LBrace || !colon {
            self.expect(TokenKind::LBrace, "':' or '{'")?;
            return self.parse_brace_body();
        }
        let mut body = Vec::new();
        loop {
            self.skip_gap(&mut body);
            if matches!(
                self.kind(),
                TokenKind::Cpu | TokenKind::Gpu | TokenKind::End | TokenKind::Eof
            ) || (overlap_braced && self.kind() == TokenKind::RBrace)
            {
                break;
            }
            body.push(self.parse_stmt()?);
        }
        if body.is_empty() {
            return Err(self.error("expected a statement"));
        }
        Ok(body)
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
                // text.replace(find, repl), or sheet.replace(column, find, repl).
                let text_replace = name_tok.text == "replace" && args.len() == 3;
                let name = data_method(&name_tok.text)
                    .map(|name| if text_replace { "text_replace" } else { name })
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
        "auth" => Some(match method {
            "hash_password" => ModuleCall::Call("auth_hash_password"),
            "hash_password_iters" => ModuleCall::Call("auth_hash_password_iters"),
            "verify_password" => ModuleCall::Call("auth_verify_password"),
            "jwt_sign" => ModuleCall::Call("auth_jwt_sign"),
            "jwt_verify" => ModuleCall::Call("auth_jwt_verify"),
            "jwt_valid" => ModuleCall::Call("auth_jwt_valid"),
            "jwt_decode" => ModuleCall::Call("auth_jwt_decode"),
            "bearer_token" => ModuleCall::Call("auth_bearer"),
            "has_role" => ModuleCall::Call("auth_has_role"),
            "has_any_role" => ModuleCall::Call("auth_has_any_role"),
            _ => ModuleCall::Missing("auth has hash_password, hash_password_iters, verify_password, jwt_sign, jwt_verify, jwt_valid, jwt_decode, bearer_token, has_role, and has_any_role"),
        }),
        "api" => Some(match method {
            "validate" => ModuleCall::Call("api_validate"),
            "to_json" => ModuleCall::Call("api_to_json"),
            "schema_json" => ModuleCall::Call("api_schema_json"),
            "table_json" => ModuleCall::Call("api_table_json"),
            "row_json" => ModuleCall::Call("api_row_json"),
            _ => ModuleCall::Missing("api has validate, to_json, schema_json, table_json, and row_json"),
        }),
        "ws" => Some(match method {
            "connect" => ModuleCall::Call("ws_connect"),
            _ => ModuleCall::Missing("ws has connect"),
        }),
        "viz" => Some(match method {
            "chart" => ModuleCall::Call("viz_chart"),
            _ => ModuleCall::Missing("viz has chart"),
        }),
        "dash" => Some(match method {
            "new" => ModuleCall::Call("dash_new"),
            _ => ModuleCall::Missing("dash has new"),
        }),
        "array" => Some(match method {
            "seed" => ModuleCall::Call("np_seed"),
            "zeros" => ModuleCall::Call("np_zeros"),
            "ones" => ModuleCall::Call("np_ones"),
            "full" => ModuleCall::Call("np_full"),
            "range" => ModuleCall::Call("np_arange"),
            "linspace" => ModuleCall::Call("np_linspace"),
            "logspace" => ModuleCall::Call("np_logspace"),
            "eye" => ModuleCall::Call("np_eye"),
            "diag" => ModuleCall::Call("np_diag"),
            "rand" => ModuleCall::Call("np_rand"),
            "randn" => ModuleCall::Call("np_randn"),
            "uniform" => ModuleCall::Call("np_uniform"),
            "new" => ModuleCall::Call("np_array"),
            "from_table" => ModuleCall::Call("np_from_table"),
            "concat" => ModuleCall::Call("np_concat"),
            "stack" => ModuleCall::Call("np_stack"),
            "vstack" => ModuleCall::Call("np_vstack"),
            "hstack" => ModuleCall::Call("np_hstack"),
            "where" => ModuleCall::Call("np_where"),
            "outer" => ModuleCall::Call("np_outer"),
            "dot" => ModuleCall::Call("nd_dot"),
            "matmul" => ModuleCall::Call("nd_matmul"),
            "add" => ModuleCall::Call("nd_add"),
            "sub" => ModuleCall::Call("nd_sub"),
            "mul" => ModuleCall::Call("nd_mul"),
            "div" => ModuleCall::Call("nd_div"),
            "maximum" => ModuleCall::Call("nd_maximum"),
            "minimum" => ModuleCall::Call("nd_minimum"),
            "abs" => ModuleCall::Call("nd_abs"),
            "sqrt" => ModuleCall::Call("nd_sqrt"),
            "exp" => ModuleCall::Call("nd_exp"),
            "log" => ModuleCall::Call("nd_log"),
            "log10" => ModuleCall::Call("nd_log10"),
            "sin" => ModuleCall::Call("nd_sin"),
            "cos" => ModuleCall::Call("nd_cos"),
            "tan" => ModuleCall::Call("nd_tan"),
            "sum" => ModuleCall::Call("nd_sum"),
            "mean" => ModuleCall::Call("nd_mean"),
            "std" => ModuleCall::Call("nd_std"),
            "var" => ModuleCall::Call("nd_var"),
            "min" => ModuleCall::Call("nd_min"),
            "max" => ModuleCall::Call("nd_max"),
            "median" => ModuleCall::Call("nd_median"),
            _ => ModuleCall::Missing("array has new, zeros, ones, full, range, linspace, logspace, eye, diag, rand, randn, uniform, seed, from_table, concat, stack, vstack, hstack, where, outer, dot, matmul, and math/reduction ops"),
        }),
        "linalg" => Some(match method {
            "det" => ModuleCall::Call("linalg_det"),
            "solve" => ModuleCall::Call("linalg_solve"),
            "inv" => ModuleCall::Call("linalg_inv"),
            "pinv" => ModuleCall::Call("linalg_pinv"),
            "lstsq" => ModuleCall::Call("linalg_lstsq"),
            "cholesky" => ModuleCall::Call("linalg_cholesky"),
            "lu_l" => ModuleCall::Call("linalg_lu_l"),
            "lu_u" => ModuleCall::Call("linalg_lu_u"),
            "lu_p" => ModuleCall::Call("linalg_lu_p"),
            "qr_q" => ModuleCall::Call("linalg_qr_q"),
            "qr_r" => ModuleCall::Call("linalg_qr_r"),
            "svd_u" => ModuleCall::Call("linalg_svd_u"),
            "svd_s" => ModuleCall::Call("linalg_svd_s"),
            "svd_vt" => ModuleCall::Call("linalg_svd_vt"),
            "eigvals" => ModuleCall::Call("linalg_eigvals"),
            "eigvecs" => ModuleCall::Call("linalg_eigvecs"),
            "eig_real" => ModuleCall::Call("linalg_eig_real"),
            "rank" => ModuleCall::Call("linalg_rank"),
            "cond" => ModuleCall::Call("linalg_cond"),
            "trace" => ModuleCall::Call("linalg_trace"),
            "norm" => ModuleCall::Call("linalg_norm"),
            _ => ModuleCall::Missing("linalg has solve, inv, pinv, det, lstsq, cholesky, lu_l, lu_u, lu_p, qr_q, qr_r, svd_u, svd_s, svd_vt, eigvals, eigvecs, eig_real, rank, cond, trace, and norm"),
        }),
        "numerics" => Some(match method {
            "fft_real" => ModuleCall::Call("sci_fft_real"),
            "fft_imag" => ModuleCall::Call("sci_fft_imag"),
            "ifft_real" => ModuleCall::Call("sci_ifft_real"),
            "ifft_imag" => ModuleCall::Call("sci_ifft_imag"),
            "rfft_mag" => ModuleCall::Call("sci_rfft_mag"),
            "fftfreq" => ModuleCall::Call("sci_fftfreq"),
            "convolve" => ModuleCall::Call("sci_convolve"),
            "trapz" => ModuleCall::Call("sci_trapz"),
            "simpson" => ModuleCall::Call("sci_simpson"),
            "quad" => ModuleCall::Call("sci_quad"),
            "ode_rk4" => ModuleCall::Call("sci_ode_rk4"),
            "ode_rk45" => ModuleCall::Call("sci_ode_rk45"),
            "ode_sys_rk4" => ModuleCall::Call("sci_ode_sys_rk4"),
            "interp_linear" => ModuleCall::Call("sci_interp_linear"),
            "interp_cubic" => ModuleCall::Call("sci_interp_cubic"),
            "polyfit" => ModuleCall::Call("sci_polyfit"),
            "polyval" => ModuleCall::Call("sci_polyval"),
            "brentq" => ModuleCall::Call("sci_brentq"),
            "newton" => ModuleCall::Call("sci_newton"),
            "minimize_1d" => ModuleCall::Call("sci_minimize_1d"),
            "minimize_nm" => ModuleCall::Call("sci_minimize_nm"),
            "minimize_bfgs" => ModuleCall::Call("sci_minimize_bfgs"),
            _ => ModuleCall::Missing("numerics has fft_real, fft_imag, ifft_real, ifft_imag, rfft_mag, fftfreq, convolve, trapz, simpson, quad, ode_rk4, ode_rk45, ode_sys_rk4, interp_linear, interp_cubic, polyfit, polyval, brentq, newton, minimize_1d, minimize_nm, and minimize_bfgs"),
        }),
        "stats" => Some(match method {
            "norm_pdf" => ModuleCall::Call("stats_norm_pdf"),
            "norm_cdf" => ModuleCall::Call("stats_norm_cdf"),
            "norm_ppf" => ModuleCall::Call("stats_norm_ppf"),
            "t_pdf" => ModuleCall::Call("stats_t_pdf"),
            "t_cdf" => ModuleCall::Call("stats_t_cdf"),
            "t_ppf" => ModuleCall::Call("stats_t_ppf"),
            "chi2_pdf" => ModuleCall::Call("stats_chi2_pdf"),
            "chi2_cdf" => ModuleCall::Call("stats_chi2_cdf"),
            "chi2_ppf" => ModuleCall::Call("stats_chi2_ppf"),
            "f_cdf" => ModuleCall::Call("stats_f_cdf"),
            "binom_pmf" => ModuleCall::Call("stats_binom_pmf"),
            "binom_cdf" => ModuleCall::Call("stats_binom_cdf"),
            "poisson_pmf" => ModuleCall::Call("stats_poisson_pmf"),
            "poisson_cdf" => ModuleCall::Call("stats_poisson_cdf"),
            "ttest_1samp" => ModuleCall::Call("stats_ttest_1samp"),
            "ttest_ind" => ModuleCall::Call("stats_ttest_ind"),
            "ttest_rel" => ModuleCall::Call("stats_ttest_rel"),
            "chisquare" => ModuleCall::Call("stats_chisquare"),
            "chi2_contingency" => ModuleCall::Call("stats_chi2_contingency"),
            "anova" => ModuleCall::Call("stats_anova"),
            "pearsonr" => ModuleCall::Call("stats_pearsonr"),
            "spearmanr" => ModuleCall::Call("stats_spearmanr"),
            "mannwhitneyu" => ModuleCall::Call("stats_mannwhitneyu"),
            _ => ModuleCall::Missing("stats has norm_pdf/cdf/ppf, t_pdf/cdf/ppf, chi2_pdf/cdf/ppf, f_cdf, binom_pmf/cdf, poisson_pmf/cdf, ttest_1samp, ttest_ind, ttest_rel, chisquare, chi2_contingency, anova, pearsonr, spearmanr, and mannwhitneyu"),
        }),
        "ml" => Some(match method {
            "linear_reg" => ModuleCall::Call("ml_linear_reg"),
            "ridge" => ModuleCall::Call("ml_ridge"),
            "lasso" => ModuleCall::Call("ml_lasso"),
            "logistic_reg" => ModuleCall::Call("ml_logistic_reg"),
            "decision_tree_clf" => ModuleCall::Call("ml_tree_clf"),
            "decision_tree_reg" => ModuleCall::Call("ml_tree_reg"),
            "random_forest_clf" => ModuleCall::Call("ml_rf_clf"),
            "random_forest_reg" => ModuleCall::Call("ml_rf_reg"),
            "gbdt_reg" => ModuleCall::Call("ml_gbdt_reg"),
            "gbdt_clf" => ModuleCall::Call("ml_gbdt_clf"),
            "knn_clf" => ModuleCall::Call("ml_knn_clf"),
            "knn_reg" => ModuleCall::Call("ml_knn_reg"),
            "svm_clf" => ModuleCall::Call("ml_svm_clf"),
            "naive_bayes" => ModuleCall::Call("ml_naive_bayes"),
            "kmeans" => ModuleCall::Call("ml_kmeans"),
            "dbscan" => ModuleCall::Call("ml_dbscan"),
            "pca" => ModuleCall::Call("ml_pca"),
            "standard_scaler" => ModuleCall::Call("ml_standard_scaler"),
            "minmax_scaler" => ModuleCall::Call("ml_minmax_scaler"),
            "load" => ModuleCall::Call("ml_load"),
            "accuracy" => ModuleCall::Call("ml_accuracy"),
            "precision" => ModuleCall::Call("ml_precision"),
            "recall" => ModuleCall::Call("ml_recall"),
            "f1_score" => ModuleCall::Call("ml_f1"),
            "roc_auc" => ModuleCall::Call("ml_roc_auc"),
            "roc_curve" => ModuleCall::Call("ml_roc_curve"),
            "confusion_matrix" => ModuleCall::Call("ml_confusion_matrix"),
            "classification_report" => ModuleCall::Call("ml_classification_report"),
            "mse" => ModuleCall::Call("ml_mse"),
            "rmse" => ModuleCall::Call("ml_rmse"),
            "mae" => ModuleCall::Call("ml_mae"),
            "r2_score" => ModuleCall::Call("ml_r2"),
            "silhouette_score" => ModuleCall::Call("ml_silhouette"),
            "split_mask" => ModuleCall::Call("ml_split_mask"),
            "take_rows" => ModuleCall::Call("ml_take_rows"),
            "cross_val_score" => ModuleCall::Call("ml_cross_val_score"),
            _ => ModuleCall::Missing("ml has linear_reg, ridge, lasso, logistic_reg, decision_tree_clf/reg, random_forest_clf/reg, gbdt_clf/reg, knn_clf/reg, svm_clf, naive_bayes, kmeans, dbscan, pca, standard_scaler, minmax_scaler, load, split_mask, take_rows, cross_val_score, and evaluation metrics"),
        }),
        "neural" => Some(match method {
            "seed" => ModuleCall::Call("nn_seed"),
            "gpu_available" => ModuleCall::Call("nn_gpu_available"),
            "use_gpu" => ModuleCall::Call("nn_use_gpu"),
            "device" => ModuleCall::Call("nn_device"),
            "set_grad" => ModuleCall::Call("nn_set_grad"),
            "clear_graph" => ModuleCall::Call("nn_clear_graph"),
            "tensor" => ModuleCall::Call("nn_tensor"),
            "from_array" => ModuleCall::Call("nn_from_ndarray"),
            "zeros" => ModuleCall::Call("nn_zeros"),
            "ones" => ModuleCall::Call("nn_ones"),
            "randn" => ModuleCall::Call("nn_randn"),
            "rand" => ModuleCall::Call("nn_rand"),
            "mse_loss" => ModuleCall::Call("nn_mse_loss"),
            "mae_loss" => ModuleCall::Call("nn_mae_loss"),
            "bce_loss" => ModuleCall::Call("nn_bce_loss"),
            "cross_entropy" => ModuleCall::Call("nn_cross_entropy"),
            "linear" => ModuleCall::Call("nn_linear"),
            "conv2d" => ModuleCall::Call("nn_conv2d"),
            "maxpool2d" => ModuleCall::Call("nn_maxpool2d"),
            "flatten" => ModuleCall::Call("nn_flatten"),
            "rnn" => ModuleCall::Call("nn_rnn"),
            "rnn_last" => ModuleCall::Call("nn_rnn_last"),
            "attention" => ModuleCall::Call("nn_attention"),
            "layernorm" => ModuleCall::Call("nn_layernorm"),
            "embedding" => ModuleCall::Call("nn_embedding"),
            "dropout" => ModuleCall::Call("nn_dropout"),
            "relu" => ModuleCall::Call("nn_act_relu"),
            "gelu" => ModuleCall::Call("nn_act_gelu"),
            "tanh" => ModuleCall::Call("nn_act_tanh"),
            "sigmoid" => ModuleCall::Call("nn_act_sigmoid"),
            "sequential" => ModuleCall::Call("nn_sequential"),
            "sgd" => ModuleCall::Call("nn_sgd"),
            "adam" => ModuleCall::Call("nn_adam"),
            _ => ModuleCall::Missing("neural has tensor, from_array, zeros, ones, randn, rand, linear, conv2d, maxpool2d, flatten, rnn, rnn_last, attention, layernorm, embedding, dropout, relu/gelu/tanh/sigmoid, sequential, mse_loss, mae_loss, bce_loss, cross_entropy, sgd, adam, seed, use_gpu, gpu_available, device, set_grad, and clear_graph"),
        }),
        "nlp" => Some(match method {
            "tokenize" => ModuleCall::Call("nlp_tokenize"),
            "ngrams" => ModuleCall::Call("nlp_ngrams"),
            "word_freq" => ModuleCall::Call("nlp_word_freq"),
            "dot_sim" => ModuleCall::Call("nlp_dot_sim"),
            "cosine_sim" => ModuleCall::Call("nlp_cosine_sim"),
            "l2_dist" => ModuleCall::Call("nlp_l2_dist"),
            "bm25_search" => ModuleCall::Call("nlp_bm25_search"),
            "vocab" => ModuleCall::Call("nlp_vocab_new"),
            "index" => ModuleCall::Call("nlp_index_new"),
            "load_index" => ModuleCall::Call("nlp_load_index"),
            _ => ModuleCall::Missing("nlp has tokenize, ngrams, word_freq, dot_sim, cosine_sim, l2_dist, bm25_search, vocab, index, and load_index"),
        }),
        "img" => Some(match method {
            "new" => ModuleCall::Call("img_new"),
            "load" => ModuleCall::Call("img_load"),
            "from_array" => ModuleCall::Call("img_from_ndarray"),
            _ => ModuleCall::Missing("img has new, load, and from_array"),
        }),
        "etl" => Some(match method {
            "validate" => ModuleCall::Call("etl_validate"),
            "is_valid" => ModuleCall::Call("etl_is_valid"),
            "valid_rows" => ModuleCall::Call("etl_valid_rows"),
            "invalid_rows" => ModuleCall::Call("etl_invalid_rows"),
            "profile" => ModuleCall::Call("etl_profile"),
            "dedup" => ModuleCall::Call("etl_dedup"),
            "dedup_keep" => ModuleCall::Call("etl_dedup_keep"),
            "duplicates" => ModuleCall::Call("etl_duplicates"),
            "cdc" => ModuleCall::Call("etl_cdc"),
            "apply_cdc" => ModuleCall::Call("etl_apply_cdc"),
            "watermark_get" => ModuleCall::Call("etl_watermark_get"),
            "watermark_set" => ModuleCall::Call("etl_watermark_set"),
            "filter_since" => ModuleCall::Call("etl_filter_since"),
            "write_parquet" => ModuleCall::Call("parquet_write"),
            "read_parquet" => ModuleCall::Call("parquet_read"),
            "parquet_schema" => ModuleCall::Call("parquet_schema"),
            "parquet_info" => ModuleCall::Call("parquet_info"),
            _ => ModuleCall::Missing("etl has validate, is_valid, valid_rows, invalid_rows, profile, dedup, dedup_keep, duplicates, cdc, apply_cdc, watermark_get, watermark_set, filter_since, write_parquet, read_parquet, parquet_schema, and parquet_info"),
        }),
        "parquet" => Some(match method {
            "write" => ModuleCall::Call("parquet_write"),
            "read" => ModuleCall::Call("parquet_read"),
            "schema" => ModuleCall::Call("parquet_schema"),
            "info" => ModuleCall::Call("parquet_info"),
            _ => ModuleCall::Missing("parquet has write, read, schema, and info"),
        }),
        "xml" => Some(match method {
            "parse" => ModuleCall::Call("xml_parse"),
            "open" => ModuleCall::Call("xml_open"),
            _ => ModuleCall::Missing("xml has parse and open"),
        }),
        "html" => Some(match method {
            "parse" => ModuleCall::Call("html_parse"),
            "open" => ModuleCall::Call("html_open"),
            _ => ModuleCall::Missing("html has parse and open"),
        }),
        "dag" => Some(match method {
            "new" => ModuleCall::Call("dag_new"),
            _ => ModuleCall::Missing("dag has new"),
        }),
        "cli" => Some(match method {
            "new" => ModuleCall::Call("cli_new"),
            _ => ModuleCall::Missing("cli has new"),
        }),
        "term" => Some(match method {
            "set_color" => ModuleCall::Call("term_set_color"),
            "bold" => ModuleCall::Call("term_bold"),
            "dim" => ModuleCall::Call("term_dim"),
            "underline" => ModuleCall::Call("term_underline"),
            "red" => ModuleCall::Call("term_red"),
            "green" => ModuleCall::Call("term_green"),
            "yellow" => ModuleCall::Call("term_yellow"),
            "blue" => ModuleCall::Call("term_blue"),
            "magenta" => ModuleCall::Call("term_magenta"),
            "cyan" => ModuleCall::Call("term_cyan"),
            "gray" => ModuleCall::Call("term_gray"),
            "badge" => ModuleCall::Call("term_badge"),
            "strip" => ModuleCall::Call("term_strip"),
            "rule" => ModuleCall::Call("term_rule"),
            "box" => ModuleCall::Call("term_box"),
            "table" => ModuleCall::Call("term_table"),
            "progress" => ModuleCall::Call("term_progress"),
            "kv" => ModuleCall::Call("term_kv"),
            _ => ModuleCall::Missing("term has set_color, bold, dim, underline, red/green/yellow/blue/magenta/cyan/gray, badge, strip, rule, box, table, progress, and kv"),
        }),
        "testing" => Some(match method {
            "new" => ModuleCall::Call("suite_new"),
            "suite" => ModuleCall::Call("suite_new"),
            _ => ModuleCall::Missing("testing has new / suite"),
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
            "rows" => "value_rows",
            "cols" => "value_cols",
            "sum" => "value_sum",
            "mean" => "value_mean",
            "min" => "value_min",
            "max" => "value_max",
            "var" => "value_var",
            "stdev" => "value_stdev",
            "prod" => "value_prod",
            "median" => "value_median",
            "quantile" => "value_quantile",
            "transpose" => "value_transpose",
            "clip" => "value_clip",
            "cumsum" => "value_cumsum",
            "cumprod" => "value_cumprod",
            "predict" => "value_predict",
            "histogram" => "value_histogram",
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
        "path" => "value_path",
        "raw_query" => "web_raw_query",
        "body" => "web_body",
        "remote" => "web_remote",
        "param" => "value_param",
        "query_or" => "web_query_or",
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
        "status" => "value_status",
        "get_status" => "web_get_status",
        "set_header" => "web_set_header",
        "set_cookie" => "web_set_cookie",
        "set_cookie_opts" => "web_set_cookie_opts",
        "clear_cookie" => "web_clear_cookie",
        "send" => "value_send",
        "text" => "value_text",
        "html" => "value_html",
        "redirect" => "web_redirect",
        "send_file" => "web_send_file",
        "render" => "web_render",
        "abort" => "web_abort",
        "attach_db" => "web_attach_db",
        "api_info" => "web_api_info",
        "doc_route" => "web_doc_route",
        "openapi_json" => "web_openapi_json",
        "enable_docs" => "web_enable_docs",
        "ws" => "web_ws_route",
        "background" => "value_background",
        "task_status" => "web_task_status",
        "task_result" => "web_task_result",
        "wait_tasks" => "web_wait_tasks",
        "validate" => "web_validate",
        "is_aborted" => "web_is_aborted",
        "bearer" => "web_bearer",
        "require_jwt" => "web_require_jwt",
        "require_role" => "web_require_role",
        "db" => "value_db",
        "json_table" => "web_resp_json_table",
        "json_row" => "web_resp_json_row",
        "json_error" => "web_json_error",
        "id" => "task_id",
        "name" => "task_name",
        "payload" => "task_payload",
        "set_result" => "task_set_result",
        "recv" => "ws_recv",
        "is_open" => "ws_is_open",
        "broadcast" => "ws_broadcast",
        "size" => "value_size",
        "axis" => "viz_axis",
        "theme" => "value_theme",
        "palette" => "viz_palette",
        "bins" => "viz_bins",
        "labels" => "value_labels",
        "col_labels" => "viz_labels",
        "add_series" => "viz_add_series",
        "add_group" => "viz_add_series",
        "add_row_data" => "viz_add_series",
        "add_xy" => "viz_add_xy",
        "add_ohlc" => "viz_add_ohlc",
        "from_table" => "viz_from_table",
        "from_table_groups" => "viz_from_table_groups",
        "from_table_matrix" => "viz_from_table_matrix",
        "from_table_ohlc" => "viz_from_table_ohlc",
        "svg" => "viz_svg",
        "embed_html" => "viz_embed_html",
        "save_svg" => "viz_save_svg",
        "save_html" => "value_save_html",
        "save_png" => "value_save_png",
        "save_ppm" => "img_save_ppm",
        "send_chart_png" => "web_send_chart_png",
        "subtitle" => "dash_subtitle",
        "export_url" => "dash_export_url",
        "kpi" => "dash_kpi",
        "filter_select" => "dash_filter_select",
        "filter_range" => "dash_filter_range",
        "filter_search" => "dash_filter_search",
        "add_chart" => "dash_add_chart",
        "add_table" => "dash_add_table",
        "add_note" => "dash_add_note",
        "ndim" => "value_ndim",
        "dim" => "nd_dim",
        "shape" => "value_shape",
        "at" => "value_at2",
        "at3" => "nd_at3",
        "at_nd" => "nd_at_nd",
        "set2" => "value_set2",
        "set3" => "nd_set3",
        "set_nd" => "nd_set_nd",
        "to_list" => "nd_to_list",
        "to_table" => "nd_to_table",
        "copy" => "nd_copy",
        "flatten" => "nd_flatten",
        "reshape" => "value_reshape",
        "squeeze" => "nd_squeeze",
        "unsqueeze" => "nd_unsqueeze",
        "permute" => "nd_permute",
        "mask" => "nd_mask",
        "add" => "value_add",
        "sub" => "value_sub",
        "mul" => "value_mul",
        "div" => "value_div",
        "gt" => "nd_gt",
        "ge" => "nd_ge",
        "lt" => "nd_lt",
        "le" => "nd_le",
        "eq_arr" => "nd_eq",
        "gt_s" => "nd_gt_s",
        "lt_s" => "nd_lt_s",
        "maximum" => "nd_maximum",
        "minimum" => "nd_minimum",
        "neg" => "value_neg",
        "std" => "nd_std",
        "argmin" => "nd_argmin",
        "argmax" => "nd_argmax",
        "any" => "nd_any",
        "all" => "nd_all",
        "sum_axis" => "value_sum_axis",
        "mean_axis" => "value_mean_axis",
        "min_axis" => "nd_min_axis",
        "max_axis" => "nd_max_axis",
        "var_axis" => "nd_var_axis",
        "std_axis" => "nd_std_axis",
        "argmin_axis" => "nd_argmin_axis",
        "argmax_axis" => "nd_argmax_axis",
        "dot" => "nd_dot",
        "matmul" => "value_matmul",
        "trace" => "linalg_trace",
        "norm" => "nd_norm",
        "fit" => "value_fit",
        "fit_x" => "ml_fit_x",
        "predict_proba" => "ml_predict_proba",
        "fit_predict" => "ml_fit_predict",
        "transform" => "ml_transform",
        "inverse_transform" => "ml_inverse_transform",
        "score" => "ml_score",
        "weights" => "ml_weights",
        "intercept" => "ml_intercept",
        "feature_importances" => "ml_feature_importances",
        "centers" => "ml_centers",
        "inertia" => "ml_inertia",
        "components" => "ml_components",
        "explained_variance_ratio" => "ml_explained_variance_ratio",
        "summary" => "value_summary",
        "save" => "value_save",
        "backward" => "tensor_backward",
        "zero_grad" => "value_zero_grad",
        "item" => "tensor_item",
        "grad" => "tensor_grad",
        "detach" => "tensor_detach",
        "to_array" => "value_to_ndarray",
        "relu" => "tensor_relu",
        "leaky_relu" => "tensor_leaky_relu",
        "sigmoid" => "tensor_sigmoid",
        "gelu" => "tensor_gelu",
        "silu" => "tensor_silu",
        "softmax" => "tensor_softmax",
        "log_softmax" => "tensor_log_softmax",
        "forward" => "layer_forward",
        "train" => "layer_train",
        "weight" => "layer_weight",
        "bias" => "layer_bias",
        "param_count" => "layer_param_count",
        "load_weights" => "layer_load",
        "step" => "optim_step",
        "clip_grad" => "optim_clip_grad",
        "set_lr" => "optim_set_lr",
        "add_tensor" => "optim_add_tensor",
        "encode" => "vocab_encode",
        "decode" => "vocab_decode",
        "tfidf" => "vocab_tfidf",
        "tfidf_query" => "vocab_tfidf_query",
        "embed" => "vocab_embed",
        "search" => "vidx_search",
        "search_l2" => "vidx_search_l2",
        "width" => "img_width",
        "height" => "img_height",
        "get_pixel" => "img_get_pixel",
        "set_pixel" => "img_set_pixel",
        "fill_rect" => "img_fill_rect",
        "draw_circle" => "img_draw_circle",
        "to_tensor" => "img_to_tensor",
        "to_gray_tensor" => "img_to_gray_tensor",
        "resize" => "img_resize",
        "crop" => "img_crop",
        "flip_h" => "img_flip_h",
        "flip_v" => "img_flip_v",
        "rotate90" => "img_rotate90",
        "grayscale" => "img_grayscale",
        "invert" => "img_invert",
        "brightness" => "img_brightness",
        "contrast" => "img_contrast",
        "threshold" => "img_threshold",
        "blur" => "img_blur",
        "sharpen" => "img_sharpen",
        "edges" => "img_edges",
        "convolve" => "img_convolve",
        "select" => "dom_select",
        "select_one" => "dom_select_one",
        "select_attr" => "dom_select_attr",
        "select_one_attr" => "dom_select_one_attr",
        "select_html" => "dom_select_html",
        "table" => "dom_table",
        "extract" => "dom_extract",
        "to_xml" => "dom_to_xml",
        "task" => "dag_task",
        "retry_delay" => "dag_retry_delay",
        "attempts" => "dag_attempts",
        "log" => "dag_log",
        "has_cycle" => "dag_has_cycle",
        "order" => "dag_order",
        "run" => "dag_run",
        "logs" => "dag_logs",
        "report" => "value_report",
        "flag" => "cli_flag",
        "option" => "cli_option",
        "required" => "cli_required",
        "parse_argv" => "cli_parse_argv",
        "parse" => "cli_parse",
        "parse_str" => "cli_parse_str",
        "get_int" => "cli_get_int",
        "get_float" => "cli_get_float",
        "positionals" => "cli_positionals",
        "error" => "cli_error",
        "help" => "cli_help",
        "case" => "suite_case",
        "group" => "suite_case",
        "assert_true" => "suite_assert_true",
        "assert_false" => "suite_assert_false",
        "assert_eq" => "suite_assert_eq",
        "assert_near" => "suite_assert_near",
        "assert_contains" => "suite_assert_contains",
        "assert_gt" => "suite_assert_gt",
        "assert_lt" => "suite_assert_lt",
        "passed" => "suite_passed",
        "failed" => "suite_failed",
        "total" => "suite_total",
        "ok" => "suite_ok",
        "results" => "suite_results",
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
            | TokenKind::Case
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

enum Step {
    Continue,
    Fail,
    OpenBlock { allow_branch: bool },
}

fn push_colon_frames(stack: &mut Vec<Frame>, mode: ColonMode, allow_branch: bool) {
    match (mode, allow_branch) {
        (ColonMode::Block, true) => stack.push(Frame::IfThen { saw_stmt: false }),
        (ColonMode::Block, false) => stack.push(Frame::EndBlock { saw_stmt: false }),
        (ColonMode::One, true) => {
            stack.push(Frame::IfAfter);
            stack.push(Frame::OneStmt { need_stmt: true });
        }
        (ColonMode::One, false) => {
            stack.push(Frame::OneStmt { need_stmt: true });
        }
    }
}

fn step_stmt(p: &mut Parser, stack: &mut Vec<Frame>) -> Step {
    let span = p.span();
    match p.kind() {
        TokenKind::If => {
            p.bump();
            if p.parse_expr().is_err() {
                return Step::Fail;
            }
            Step::OpenBlock { allow_branch: true }
        }
        TokenKind::While => {
            p.bump();
            if p.parse_expr().is_err() {
                return Step::Fail;
            }
            Step::OpenBlock { allow_branch: false }
        }
        TokenKind::Parallel | TokenKind::For => {
            if p.parse_for_header().is_err() {
                return Step::Fail;
            }
            Step::OpenBlock { allow_branch: false }
        }
        TokenKind::Switch => {
            p.bump();
            if p.parse_expr().is_err() {
                return Step::Fail;
            }
            p.skip_nl();
            let braced = p.eat(TokenKind::LBrace);
            if !braced && !p.eat(TokenKind::Colon) {
                return Step::Fail;
            }
            stack.push(Frame::Switch {
                braced,
                in_arm: false,
            });
            Step::Continue
        }
        TokenKind::Match => {
            p.bump();
            if p.parse_expr().is_err() {
                return Step::Fail;
            }
            p.skip_nl();
            let braced = p.eat(TokenKind::LBrace);
            if !braced && !p.eat(TokenKind::Colon) {
                return Step::Fail;
            }
            stack.push(Frame::Match {
                braced,
                in_arm: false,
            });
            Step::Continue
        }
        TokenKind::Overlap => {
            p.bump();
            p.skip_nl();
            p.eat(TokenKind::Colon);
            p.skip_nl();
            let braced = p.eat(TokenKind::LBrace);
            stack.push(Frame::Overlap {
                braced,
                in_arm: false,
            });
            Step::Continue
        }
        _ => {
            if p.parse_simple_stmt(span).is_err() {
                Step::Fail
            } else {
                Step::Continue
            }
        }
    }
}

fn resolve_chunk(
    tokens: &[Token],
    start_i: usize,
    in_value_fn: bool,
    mut stack: Vec<Frame>,
    trail: &mut Vec<(usize, ColonMode)>,
    failed: &mut HashSet<(usize, Vec<Frame>)>,
    end_pos: &mut usize,
) -> bool {
    let entry_key = (start_i, stack.clone());
    if failed.contains(&entry_key) {
        return false;
    }
    let mut p = Parser {
        tokens,
        i: start_i,
        paren: 0,
        in_value_fn,
        decisions: HashMap::new(),
    };
    loop {
        let Some(&top) = stack.last() else {
            *end_pos = p.i;
            return true;
        };
        let step = match top {
            Frame::TopLevel { started } => {
                p.skip_sep();
                if p.kind() == TokenKind::Eof || (started && p.starts_item()) {
                    *end_pos = p.i;
                    return true;
                }
                if matches!(
                    p.kind(),
                    TokenKind::End | TokenKind::Else | TokenKind::Elif | TokenKind::RBrace
                ) {
                    Step::Fail
                } else {
                    if let Some(Frame::TopLevel { started: s }) = stack.last_mut() {
                        *s = true;
                    }
                    if matches!(p.kind(), TokenKind::Fn | TokenKind::Gpu) {
                        match p.parse_fn_header() {
                            Err(_) => Step::Fail,
                            Ok((_, name, _, ret)) => {
                                p.in_value_fn = ret.is_some() || name == "main";
                                Step::OpenBlock { allow_branch: false }
                            }
                        }
                    } else {
                        step_stmt(&mut p, &mut stack)
                    }
                }
            }
            Frame::Brace => {
                p.skip_sep();
                if p.eat(TokenKind::RBrace) {
                    stack.pop();
                    Step::Continue
                } else if matches!(
                    p.kind(),
                    TokenKind::End | TokenKind::Else | TokenKind::Elif | TokenKind::Eof
                ) {
                    Step::Fail
                } else {
                    step_stmt(&mut p, &mut stack)
                }
            }
            Frame::EndBlock { saw_stmt } => {
                p.skip_sep();
                if p.kind() == TokenKind::End {
                    if !saw_stmt {
                        Step::Fail
                    } else {
                        p.bump();
                        stack.pop();
                        Step::Continue
                    }
                } else if matches!(
                    p.kind(),
                    TokenKind::Else | TokenKind::Elif | TokenKind::RBrace | TokenKind::Eof
                ) {
                    Step::Fail
                } else {
                    if let Some(Frame::EndBlock { saw_stmt: s }) = stack.last_mut() {
                        *s = true;
                    }
                    step_stmt(&mut p, &mut stack)
                }
            }
            Frame::IfThen { saw_stmt } => {
                p.skip_sep();
                if p.kind() == TokenKind::End {
                    if !saw_stmt {
                        Step::Fail
                    } else {
                        p.bump();
                        stack.pop();
                        Step::Continue
                    }
                } else if matches!(p.kind(), TokenKind::Elif | TokenKind::Else) {
                    if !saw_stmt {
                        Step::Fail
                    } else {
                        stack.pop();
                        if p.eat(TokenKind::Elif) {
                            if p.parse_expr().is_err() {
                                Step::Fail
                            } else {
                                Step::OpenBlock { allow_branch: true }
                            }
                        } else {
                            p.bump();
                            p.skip_nl();
                            if p.eat(TokenKind::If) || p.eat(TokenKind::Elif) {
                                if p.parse_expr().is_err() {
                                    Step::Fail
                                } else {
                                    Step::OpenBlock { allow_branch: true }
                                }
                            } else {
                                Step::OpenBlock { allow_branch: false }
                            }
                        }
                    }
                } else if matches!(p.kind(), TokenKind::RBrace | TokenKind::Eof) {
                    Step::Fail
                } else {
                    if let Some(Frame::IfThen { saw_stmt: s }) = stack.last_mut() {
                        *s = true;
                    }
                    step_stmt(&mut p, &mut stack)
                }
            }
            Frame::IfAfter => {
                let before_sep = p.i;
                p.skip_sep();
                if p.eat(TokenKind::Elif) {
                    stack.pop();
                    if p.parse_expr().is_err() {
                        Step::Fail
                    } else {
                        Step::OpenBlock { allow_branch: true }
                    }
                } else if p.eat(TokenKind::Else) {
                    stack.pop();
                    p.skip_nl();
                    if p.eat(TokenKind::If) || p.eat(TokenKind::Elif) {
                        if p.parse_expr().is_err() {
                            Step::Fail
                        } else {
                            Step::OpenBlock { allow_branch: true }
                        }
                    } else {
                        Step::OpenBlock { allow_branch: false }
                    }
                } else {
                    p.i = before_sep;
                    stack.pop();
                    Step::Continue
                }
            }
            Frame::OneStmt { need_stmt } => {
                if need_stmt {
                    p.skip_nl();
                    if let Some(Frame::OneStmt { need_stmt: n }) = stack.last_mut() {
                        *n = false;
                    }
                    step_stmt(&mut p, &mut stack)
                } else {
                    p.skip_nl();
                    if p.eat(TokenKind::Semi) {
                        p.skip_nl();
                        if matches!(
                            p.kind(),
                            TokenKind::End
                                | TokenKind::Else
                                | TokenKind::Elif
                                | TokenKind::RBrace
                                | TokenKind::Eof
                        ) {
                            stack.pop();
                        } else if let Some(Frame::OneStmt { need_stmt: n }) = stack.last_mut() {
                            *n = true;
                        }
                    } else {
                        stack.pop();
                    }
                    Step::Continue
                }
            }
            Frame::Switch { braced, in_arm } => {
                p.skip_sep();
                if braced && p.eat(TokenKind::RBrace) {
                    stack.pop();
                    Step::Continue
                } else if !braced && p.eat(TokenKind::End) {
                    stack.pop();
                    Step::Continue
                } else if p.eat(TokenKind::Case) {
                    if p.parse_expr().is_err() {
                        Step::Fail
                    } else {
                        p.skip_nl();
                        p.eat(TokenKind::Colon);
                        if let Some(Frame::Switch { in_arm: a, .. }) = stack.last_mut() {
                            *a = true;
                        }
                        Step::Continue
                    }
                } else if p.eat(TokenKind::Else) {
                    p.skip_nl();
                    p.eat(TokenKind::Colon);
                    if let Some(Frame::Switch { in_arm: a, .. }) = stack.last_mut() {
                        *a = true;
                    }
                    Step::Continue
                } else if !in_arm
                    || p.kind() == TokenKind::Eof
                    || (!braced && p.kind() == TokenKind::RBrace)
                    || (braced && p.kind() == TokenKind::End)
                {
                    Step::Fail
                } else {
                    step_stmt(&mut p, &mut stack)
                }
            }
            Frame::Match { braced, in_arm } => {
                p.skip_sep();
                if braced && p.eat(TokenKind::RBrace) {
                    stack.pop();
                    Step::Continue
                } else if !braced && p.eat(TokenKind::End) {
                    stack.pop();
                    Step::Continue
                } else if p.eat(TokenKind::Case) {
                    let mut ok = p.expect_ident().is_ok();
                    if ok && p.eat(TokenKind::LParen) {
                        p.skip_nl();
                        if !p.eat(TokenKind::RParen) {
                            loop {
                                if p.expect_ident().is_err() {
                                    ok = false;
                                    break;
                                }
                                p.skip_nl();
                                if p.eat(TokenKind::Comma) {
                                    p.skip_nl();
                                    if p.kind() == TokenKind::RParen {
                                        break;
                                    }
                                    continue;
                                }
                                break;
                            }
                            if ok && p.expect(TokenKind::RParen, "')'").is_err() {
                                ok = false;
                            }
                        }
                    }
                    if !ok {
                        Step::Fail
                    } else {
                        p.skip_nl();
                        p.eat(TokenKind::Colon);
                        if let Some(Frame::Match { in_arm: a, .. }) = stack.last_mut() {
                            *a = true;
                        }
                        Step::Continue
                    }
                } else if p.eat(TokenKind::Else) {
                    p.skip_nl();
                    p.eat(TokenKind::Colon);
                    if let Some(Frame::Match { in_arm: a, .. }) = stack.last_mut() {
                        *a = true;
                    }
                    Step::Continue
                } else if !in_arm
                    || p.kind() == TokenKind::Eof
                    || (!braced && p.kind() == TokenKind::RBrace)
                    || (braced && p.kind() == TokenKind::End)
                {
                    Step::Fail
                } else {
                    step_stmt(&mut p, &mut stack)
                }
            }
            Frame::Overlap { braced, in_arm } => {
                p.skip_sep();
                if braced && p.eat(TokenKind::RBrace) {
                    stack.pop();
                    Step::Continue
                } else if !braced && p.eat(TokenKind::End) {
                    stack.pop();
                    Step::Continue
                } else if p.eat(TokenKind::Cpu) || p.eat(TokenKind::Gpu) {
                    p.skip_nl();
                    let colon = p.eat(TokenKind::Colon);
                    p.skip_nl();
                    if p.kind() == TokenKind::LBrace || !colon {
                        if !p.eat(TokenKind::LBrace) {
                            Step::Fail
                        } else {
                            if let Some(Frame::Overlap { in_arm: a, .. }) = stack.last_mut() {
                                *a = false;
                            }
                            stack.push(Frame::Brace);
                            Step::Continue
                        }
                    } else {
                        if let Some(Frame::Overlap { in_arm: a, .. }) = stack.last_mut() {
                            *a = true;
                        }
                        Step::Continue
                    }
                } else if !in_arm
                    || p.kind() == TokenKind::Eof
                    || (!braced && p.kind() == TokenKind::RBrace)
                    || (braced && p.kind() == TokenKind::End)
                {
                    Step::Fail
                } else {
                    step_stmt(&mut p, &mut stack)
                }
            }
        };
        match step {
            Step::Continue => {}
            Step::Fail => {
                failed.insert(entry_key);
                return false;
            }
            Step::OpenBlock { allow_branch } => {
                p.skip_nl();
                let colon_idx = p.i;
                let colon_line = p.span().line;
                let colon = p.eat(TokenKind::Colon);
                p.skip_nl();
                let prefer_block = colon && p.span().line > colon_line;
                if p.kind() == TokenKind::LBrace || !colon {
                    if !p.eat(TokenKind::LBrace) {
                        failed.insert(entry_key);
                        return false;
                    }
                    if allow_branch {
                        stack.push(Frame::IfAfter);
                    }
                    stack.push(Frame::Brace);
                    continue;
                }
                let (first, second) = if prefer_block {
                    (ColonMode::Block, ColonMode::One)
                } else {
                    (ColonMode::One, ColonMode::Block)
                };
                let body_i = p.i;
                let mark = trail.len();
                let mut first_stack = stack.clone();
                push_colon_frames(&mut first_stack, first, allow_branch);
                trail.push((colon_idx, first));
                if resolve_chunk(
                    tokens,
                    body_i,
                    p.in_value_fn,
                    first_stack,
                    trail,
                    failed,
                    end_pos,
                ) {
                    return true;
                }
                trail.truncate(mark);
                push_colon_frames(&mut stack, second, allow_branch);
                trail.push((colon_idx, second));
                if resolve_chunk(
                    tokens,
                    body_i,
                    p.in_value_fn,
                    stack,
                    trail,
                    failed,
                    end_pos,
                ) {
                    return true;
                }
                trail.truncate(mark);
                failed.insert(entry_key);
                return false;
            }
        }
    }
}

fn resolve_all_blocks(tokens: &[Token]) -> HashMap<usize, ColonMode> {
    let mut decisions = HashMap::new();
    let mut p = Parser {
        tokens,
        i: 0,
        paren: 0,
        in_value_fn: true,
        decisions: HashMap::new(),
    };
    p.skip_sep();
    while p.kind() != TokenKind::Eof {
        match p.kind() {
            TokenKind::Import => {
                p.bump();
                if p.expect(TokenKind::String, "a file path string").is_err() {
                    break;
                }
                p.skip_sep();
                continue;
            }
            TokenKind::Struct => {
                let span = p.span();
                p.bump();
                if p.parse_struct(span).is_err() {
                    break;
                }
                p.skip_sep();
                continue;
            }
            TokenKind::Enum => {
                let span = p.span();
                p.bump();
                if p.parse_enum(span).is_err() {
                    break;
                }
                p.skip_sep();
                continue;
            }
            TokenKind::Extern => {
                p.bump();
                if p.expect(TokenKind::Fn, "'def'").is_err()
                    || p.expect_ident().is_err()
                    || p.parse_params_opt().is_err()
                    || p.parse_ret_type().is_err()
                {
                    break;
                }
                p.skip_sep();
                continue;
            }
            _ => {}
        }
        let mut trail: Vec<(usize, ColonMode)> = Vec::new();
        let mut failed: HashSet<(usize, Vec<Frame>)> = HashSet::new();
        let mut end_pos = p.i;
        if resolve_chunk(
            tokens,
            p.i,
            true,
            vec![Frame::TopLevel { started: false }],
            &mut trail,
            &mut failed,
            &mut end_pos,
        ) {
            for (idx, mode) in trail {
                decisions.insert(idx, mode);
            }
            p.i = end_pos;
            p.skip_sep();
        } else {
            break;
        }
    }
    decisions
}

pub fn parse(tokens: &[Token]) -> Result<Program> {
    if tokens.is_empty() {
        return Err(CompileError::bare("empty token stream"));
    }
    let decisions = resolve_all_blocks(tokens);
    let mut parser = Parser {
        tokens,
        i: 0,
        paren: 0,
        in_value_fn: true,
        decisions,
    };
    parser.parse_program()
}
