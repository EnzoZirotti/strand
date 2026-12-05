use crate::error::Span;

#[derive(Clone, Debug)]
pub struct Program {
    pub items: Vec<Item>,
}

#[derive(Clone, Debug)]
pub struct Param {
    pub name: String,
    pub ty: AstTy,
    pub span: Span,
}

#[derive(Clone, Debug)]
pub enum Item {
    Extern {
        name: String,
        params: Vec<Param>,
        ret: AstTy,
        span: Span,
    },
    Function {
        gpu: bool,
        name: String,
        params: Vec<Param>,
        ret: Option<AstTy>,
        body: Vec<Stmt>,
        span: Span,
    },
    Struct {
        name: String,
        fields: Vec<Param>,
        span: Span,
    },
    Enum {
        name: String,
        variants: Vec<Variant>,
        span: Span,
    },
    Import {
        path: String,
        span: Span,
    },
}

#[derive(Clone, Debug)]
pub struct Variant {
    pub name: String,
    pub fields: Vec<Param>,
    pub span: Span,
}

#[derive(Clone, Debug)]
pub enum AstTy {
    Named(String, Span),
    Ptr(Box<AstTy>),
}

impl AstTy {
    pub fn span(&self) -> Span {
        match self {
            AstTy::Named(_, span) => *span,
            AstTy::Ptr(inner) => inner.span(),
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AssignOp {
    Eq,
    Add,
    Sub,
    Mul,
    Div,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum UnaryOp {
    Neg,
    Not,
    Deref,
    Addr,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum BinOp {
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Eq,
    Ne,
    Lt,
    Gt,
    Le,
    Ge,
    And,
    Or,
}

#[derive(Clone, Debug)]
pub struct Stmt {
    pub kind: StmtKind,
    pub span: Span,
    pub semi: bool,
}

#[derive(Clone, Debug)]
pub enum StmtKind {
    Let {
        name: String,
        ty: Option<AstTy>,
        init: Option<Expr>,
    },
    Set {
        lhs: Expr,
        op: AssignOp,
        rhs: Expr,
    },
    Expr(Expr),
    If {
        cond: Expr,
        then_body: Vec<Stmt>,
        else_body: Vec<Stmt>,
    },
    While {
        cond: Expr,
        body: Vec<Stmt>,
    },
    For {
        parallel: bool,
        index: String,
        start: Expr,
        end: Expr,
        reduce: Option<String>,
        body: Vec<Stmt>,
    },
    Return(Option<Expr>),
    Overlap {
        cpu: Vec<Stmt>,
        gpu: Vec<Stmt>,
    },
    AtomicAdd {
        lhs: Expr,
        rhs: Expr,
    },
    Break,
    Continue,
    Switch {
        expr: Expr,
        cases: Vec<(Expr, Vec<Stmt>)>,
        default: Vec<Stmt>,
    },
    Match {
        expr: Expr,
        arms: Vec<MatchArm>,
        default: Vec<Stmt>,
    },
}

#[derive(Clone, Debug)]
pub struct MatchArm {
    pub variant: String,
    pub bindings: Vec<String>,
    pub body: Vec<Stmt>,
    pub span: Span,
}

#[derive(Clone, Debug)]
pub struct Expr {
    pub kind: ExprKind,
    pub span: Span,
}

#[derive(Clone, Debug)]
pub enum ExprKind {
    Int(String),
    Float(String),
    Bool(bool),
    Str(String),
    Null,
    Var(String),
    Unary {
        op: UnaryOp,
        expr: Box<Expr>,
    },
    Binary {
        op: BinOp,
        left: Box<Expr>,
        right: Box<Expr>,
    },
    Call {
        name: String,
        args: Vec<Expr>,
    },
    Index {
        base: Box<Expr>,
        index: Box<Expr>,
        index2: Option<Box<Expr>>,
    },
    Cast {
        expr: Box<Expr>,
        ty: AstTy,
    },
    Sizeof(AstTy),
    Spawn {
        name: String,
        args: Vec<Expr>,
    },
}
