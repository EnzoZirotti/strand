#[derive(Clone, Copy, PartialEq, Eq)]
pub(crate) enum Form {
    Const,
    Abs,
    MinMax,
    Pred,
    Unary,
    Binary,
    Fma,
}

struct Item {
    name: &'static str,
    form: Form,
}

const ITEMS: &[Item] = &[
    Item { name: "abs", form: Form::Abs },
    Item { name: "acos", form: Form::Unary },
    Item { name: "acosh", form: Form::Unary },
    Item { name: "asin", form: Form::Unary },
    Item { name: "asinh", form: Form::Unary },
    Item { name: "atan", form: Form::Unary },
    Item { name: "atan2", form: Form::Binary },
    Item { name: "atanh", form: Form::Unary },
    Item { name: "cbrt", form: Form::Unary },
    Item { name: "ceil", form: Form::Unary },
    Item { name: "copysign", form: Form::Binary },
    Item { name: "cos", form: Form::Unary },
    Item { name: "cosh", form: Form::Unary },
    Item { name: "e", form: Form::Const },
    Item { name: "erf", form: Form::Unary },
    Item { name: "erfc", form: Form::Unary },
    Item { name: "exp", form: Form::Unary },
    Item { name: "exp2", form: Form::Unary },
    Item { name: "expm1", form: Form::Unary },
    Item { name: "floor", form: Form::Unary },
    Item { name: "fma", form: Form::Fma },
    Item { name: "fmod", form: Form::Binary },
    Item { name: "hypot", form: Form::Binary },
    Item { name: "inf", form: Form::Const },
    Item { name: "isfinite", form: Form::Pred },
    Item { name: "isinf", form: Form::Pred },
    Item { name: "isnan", form: Form::Pred },
    Item { name: "lgamma", form: Form::Unary },
    Item { name: "log", form: Form::Unary },
    Item { name: "log10", form: Form::Unary },
    Item { name: "log1p", form: Form::Unary },
    Item { name: "log2", form: Form::Unary },
    Item { name: "max", form: Form::MinMax },
    Item { name: "min", form: Form::MinMax },
    Item { name: "nan", form: Form::Const },
    Item { name: "pi", form: Form::Const },
    Item { name: "pow", form: Form::Binary },
    Item { name: "round", form: Form::Unary },
    Item { name: "sin", form: Form::Unary },
    Item { name: "sinh", form: Form::Unary },
    Item { name: "sqrt", form: Form::Unary },
    Item { name: "tan", form: Form::Unary },
    Item { name: "tanh", form: Form::Unary },
    Item { name: "tgamma", form: Form::Unary },
    Item { name: "trunc", form: Form::Unary },
];

pub(crate) fn lookup(name: &str) -> Option<(&'static str, Form)> {
    ITEMS
        .iter()
        .find(|item| item.name == name)
        .map(|item| (item.name, item.form))
}

pub(crate) fn arity(form: Form) -> usize {
    match form {
        Form::Const => 0,
        Form::Abs | Form::Pred | Form::Unary => 1,
        Form::MinMax | Form::Binary => 2,
        Form::Fma => 3,
    }
}
