use crate::ast::{AssignOp, BinOp, UnaryOp};
use crate::error::Span;

#[derive(Clone, Debug, PartialEq, Eq, Hash)]
pub enum Ty {
    I8,
    I32,
    I64,
    F32,
    F64,
    Bool,
    Void,
    Table,
    List,
    Map,
    Db,
    WebApp,
    WebCtx,
    WsConn,
    WebTask,
    Chart,
    Dash,
    Array,
    Model,
    Tensor,
    Layer,
    Optim,
    Vocab,
    VecIndex,
    Image,
    Dom,
    Dag,
    Cli,
    Suite,
    Ptr(Box<Ty>),
    Struct(String),
    Enum(String),
}

impl Ty {
    pub fn is_int(&self) -> bool {
        matches!(self, Ty::I8 | Ty::I32 | Ty::I64)
    }

    pub fn is_float(&self) -> bool {
        matches!(self, Ty::F32 | Ty::F64)
    }

    pub fn is_numeric(&self) -> bool {
        self.is_int() || self.is_float()
    }

    pub fn is_ptr(&self) -> bool {
        matches!(self, Ty::Ptr(_))
    }

    pub fn is_handle(&self) -> bool {
        matches!(self, Ty::Table | Ty::List | Ty::Map | Ty::Db | Ty::WebApp | Ty::WebCtx | Ty::WsConn | Ty::WebTask | Ty::Chart | Ty::Dash | Ty::Array | Ty::Model | Ty::Tensor | Ty::Layer | Ty::Optim | Ty::Vocab | Ty::VecIndex | Ty::Image | Ty::Dom | Ty::Dag | Ty::Cli | Ty::Suite)
    }

    pub fn display(&self) -> String {
        match self {
            Ty::I8 => "byte".into(),
            Ty::I32 => "i32".into(),
            Ty::I64 => "int".into(),
            Ty::F32 => "f32".into(),
            Ty::F64 => "float".into(),
            Ty::Bool => "bool".into(),
            Ty::Void => "void".into(),
            Ty::Table => "table".into(),
            Ty::List => "list".into(),
            Ty::Map => "map".into(),
            Ty::Db => "db".into(),
            Ty::WebApp => "app".into(),
            Ty::WebCtx => "web".into(),
            Ty::WsConn => "ws".into(),
            Ty::WebTask => "task".into(),
            Ty::Chart => "chart".into(),
            Ty::Dash => "dash".into(),
            Ty::Array => "array".into(),
            Ty::Model => "model".into(),
            Ty::Tensor => "tensor".into(),
            Ty::Layer => "layer".into(),
            Ty::Optim => "optimizer".into(),
            Ty::Vocab => "vocab".into(),
            Ty::VecIndex => "vecindex".into(),
            Ty::Image => "image".into(),
            Ty::Dom => "dom".into(),
            Ty::Dag => "dag".into(),
            Ty::Cli => "cli".into(),
            Ty::Suite => "suite".into(),
            Ty::Struct(name) | Ty::Enum(name) => name.clone(),
            Ty::Ptr(inner) if **inner == Ty::I8 => "text".into(),
            Ty::Ptr(inner) => format!("*{}", inner.display()),
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ReduceOp {
    Add,
    Mul,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CallKind {
    User,
    Extern,
    Builtin,
    GpuLaunch,
    GpuDevice,
}

#[derive(Clone, Debug)]
pub struct StructDef {
    pub name: String,
    pub fields: Vec<(String, Ty)>,
}

#[derive(Clone, Debug)]
pub struct EnumDef {
    pub name: String,
    pub variants: Vec<(String, Vec<(String, Ty)>)>,
}

#[derive(Clone, Debug)]
pub struct Program {
    pub externs: Vec<Extern>,
    pub functions: Vec<Function>,
    pub structs: Vec<StructDef>,
    pub enums: Vec<EnumDef>,
    pub break_line: u32,
}

#[derive(Clone, Debug)]
pub struct Extern {
    pub name: String,
    pub params: Vec<(String, Ty)>,
    pub ret: Ty,
}

#[derive(Clone, Debug)]
pub struct Function {
    pub name: String,
    pub gpu: bool,
    pub params: Vec<(String, Ty)>,
    pub ret: Ty,
    pub body: Vec<Stmt>,
    pub span: Span,
    pub launch_param: Option<usize>,
}

#[derive(Clone, Debug)]
pub struct Reduce {
    pub var: String,
    pub op: ReduceOp,
    pub ty: Ty,
}

#[derive(Clone, Debug)]
pub struct Stmt {
    pub kind: StmtKind,
    pub span: Span,
}

#[derive(Clone, Debug)]
pub enum StmtKind {
    Let {
        name: String,
        ty: Ty,
        init: Option<Expr>,
    },
    Set {
        lhs: LValue,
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
        index: String,
        start: Expr,
        end: Expr,
        body: Vec<Stmt>,
    },
    Parallel {
        index: String,
        start: Expr,
        end: Expr,
        reduce: Option<Reduce>,
        body: Vec<Stmt>,
    },
    Return(Option<Expr>),
    Overlap {
        cpu: Vec<Stmt>,
        gpu: Expr,
    },
    AtomicAdd {
        lhs: LValue,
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
    pub tag: i64,
    pub bindings: Vec<(String, Ty)>,
    pub body: Vec<Stmt>,
}

#[derive(Clone, Debug)]
pub enum LValue {
    Var { name: String, ty: Ty },
    Index { base: Expr, index: Expr, elem: Ty },
    Deref { ptr: Expr, elem: Ty },
    Field { base: Expr, name: String, ty: Ty },
}

impl LValue {
    pub fn ty(&self) -> &Ty {
        match self {
            LValue::Var { ty, .. }
            | LValue::Index { elem: ty, .. }
            | LValue::Deref { elem: ty, .. }
            | LValue::Field { ty, .. } => ty,
        }
    }
}

#[derive(Clone, Debug)]
pub struct FieldGroup {
    pub tag: i64,
    pub fields: Vec<(String, Ty)>,
}

#[derive(Clone, Debug)]
pub struct Expr {
    pub kind: ExprKind,
    pub ty: Ty,
    pub span: Span,
}

#[derive(Clone, Debug)]
pub enum ExprKind {
    Int(i64),
    Float(f64),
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
        kind: CallKind,
    },
    Index {
        base: Box<Expr>,
        index: Box<Expr>,
    },
    Cast {
        expr: Box<Expr>,
    },
    Sizeof(Ty),
    Addr(Box<LValue>),
    Field { base: Box<Expr>, name: String },
    Make {
        tag: i64,
        args: Vec<Expr>,
    },
    TypeName {
        base: Box<Expr>,
        name: String,
    },
    VariantName {
        base: Box<Expr>,
        names: Vec<String>,
    },
    IsCase {
        base: Box<Expr>,
        name: Box<Expr>,
        tag: Option<i64>,
    },
    Fields {
        base: Box<Expr>,
        groups: Vec<FieldGroup>,
    },
    Spawn {
        name: String,
        args: Vec<Expr>,
    },
    FnRef(String),
}
